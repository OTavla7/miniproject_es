#include "audio_dsp.h"
#include "profiling.h"
#include "arm_math.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

#define LOOP_AROUND_SIZE     (DSP_FRAME_SIZE * 2U)
#define DSP_PI               3.14159265358979323846f

// --- TUNING KNOBS ---
#define VAD_START_THRESH   120U    // Avg |sample| to trigger word capture
#define VAD_END_THRESH     35U    // Avg |sample| below which counts as silence
#define VAD_SILENCE_FRAMES 2U     // ~256 ms of silence ends the word (2 * 128 ms)
#define MIN_WORD_FRAMES    1U     // Ignore brief clicks/taps (< 128 ms)


#if PROFILING
extern uint32_t t0, active_cycles;
#endif

extern volatile bool dfsdm_half_ready;
extern volatile bool dfsdm_full_ready;

static int32_t dfsdm_buf[LOOP_AROUND_SIZE];     // buffer to hold 2 frames: first half has 1 frame and second another using loop around
static int32_t dc_acc = 0;
# if DEBUG_MODE
static uint32_t last_energy_log_ms = 0;
# endif

static arm_rfft_fast_instance_f32 fft_inst;
static float hann_win[DSP_FRAME_SIZE];
static float fft_in[DSP_FRAME_SIZE];
static float fft_out[DSP_FRAME_SIZE];
static float fft_mag[DSP_FRAME_SIZE / 2U];

// 60 log-spaced FFT bin edges covering ~250 Hz to ~7992 Hz (bin = 7.8125 Hz)
static const uint16_t band_edges[DSP_NUM_BANDS + 1] = {
    32,  34,  36,  38,  40,  43,  45,  48,  51,  54,
    57,  60,  64,  68,  72,  76,  81,  85,  90,  96,
    102, 108, 114, 121, 128, 136, 144, 152, 161, 171,
    181, 192, 203, 215, 228, 242, 256, 271, 287, 304,
    322, 342, 362, 383, 406, 430, 456, 483, 512, 542,
    574, 608, 645, 683, 724, 767, 812, 860, 912, 966,
    1023
};


void audio_dsp_init(void) {
    // init fft struct for fft
    arm_rfft_fast_init_f32(&fft_inst, DSP_FRAME_SIZE);
    
    // initialization of hann_win array (bell curved, 0 at ends)
    for (uint32_t i = 0; i < DSP_FRAME_SIZE; i++) {
        hann_win[i] = 0.5f * (1.0f - cosf(2.0f * DSP_PI * (float)i / (float)(DSP_FRAME_SIZE - 1U)));
    }
}

// Wait for one 2048-sample DMA slice, remove DC offset, return average amplitude
static uint32_t read_slice(float *pcm_float) {
    uint32_t start = 0;

#if PROFILING
    active_cycles += profiling_stop(t0);
#endif

    while (1) {
        if (dfsdm_half_ready) {
            dfsdm_half_ready = false;
            start = 0;
            break;
        }
        if (dfsdm_full_ready) {
            dfsdm_full_ready = false;
            start = DSP_FRAME_SIZE;
            break;
        }
        __WFI();
    }

#if PROFILING
    t0 = profiling_start();
#endif

    uint32_t energy_sum = 0;
    for (uint32_t i = 0; i < DSP_FRAME_SIZE; i++) {
        int32_t raw = dfsdm_buf[start + i] >> 8;    // discard channel index 8 bits
        dc_acc += raw - (dc_acc >> 10);             // adjust DC offset tracker (baseline magnitude of environment)
        int32_t centered = raw - (dc_acc >> 10);    // adjusted value from microphone

        if (pcm_float != NULL) {
            pcm_float[i] = (float)centered * hann_win[i]; // converts slice into bell shaped window
        }
        energy_sum += (uint32_t)((centered < 0) ? -centered : centered);
    }


    # if DEBUG_MODE
    if (HAL_GetTick() - last_energy_log_ms >= 200U) {
        last_energy_log_ms = HAL_GetTick();
        printf("[VAD] energy_sum=%d | avg=%d | start_thresh=%d\r\n", energy_sum, energy_sum / DSP_FRAME_SIZE, VAD_START_THRESH);
    }
    # endif

    run_mode_timer_update();    // check sysTick/timer every 128ms

    return energy_sum / DSP_FRAME_SIZE;
}

// start microphone
bool audio_mic_start(void) {
    dc_acc = 0;
    dfsdm_half_ready = false;
    dfsdm_full_ready = false;
    # if DEBUG_MODE
    last_energy_log_ms = HAL_GetTick();
    # endif

    // start DMA: Mic periferal directly to memory
    if (HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, dfsdm_buf, LOOP_AROUND_SIZE) != HAL_OK) {
        return false;
    }

    // Discard first 2 slices (~256 ms) so mic startup pop & DC tracker settle
    for (uint32_t i = 0; i < 2U; i++) {
        read_slice(NULL);
    }

    return true;
}

// stop DMA/Mic connection
void audio_mic_stop(void) {
    HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0);
}

// Compute 60 volume-normalized log-energy bands via CMSIS-DSP
static void extract_bands(float out_bands[DSP_NUM_BANDS]) {
    // do fft on fft_in to get frequencies/magnitude into fft_out
    // fft_in is rubish afterwards
    // compute forward rfft (lab)
    arm_rfft_fast_f32(&fft_inst, fft_in, fft_out, 0);
    
    // discard phase of frequencies
    // compute magnitude in-place (lab)
    arm_cmplx_mag_f32(fft_out, fft_mag, DSP_FRAME_SIZE / 2U);

    float mean = 0.0f;
    for (uint32_t b = 0; b < DSP_NUM_BANDS; b++) {
        float sum = 0.0f;
        for (uint32_t k = band_edges[b]; k < band_edges[b + 1]; k++) {
            sum += fft_mag[k];
        }
        // compute log scale of sum for better DTW difference calc
        // + 1 because logf:(0,inf) -> RR
        out_bands[b] = logf(1.0f + sum);
        mean += out_bands[b];
    }

    mean /= (float)DSP_NUM_BANDS;
    for (uint32_t b = 0; b < DSP_NUM_BANDS; b++) {
        out_bands[b] -= mean;
    }
}

bool audio_capture_word(KeywordTemplate_t *out) {
    memset(out, 0, sizeof(KeywordTemplate_t)); // reset out

    while (1) {
        uint32_t energy = 0;

        // Wait until voice crosses start threshold 
        // CPU in sleep mode: no fft, just microphone recording and DMA putting data into dfsdm_buf (memory)
        while ((energy = read_slice(fft_in)) < VAD_START_THRESH){}
        // energy = read_slice(fft_in);

        // Capture active frames until silence returns or max length reached
        // enteres here if mic hear sound above threshold
        uint32_t frames = 0;
        uint32_t silent = 0;
        extract_bands(out->bands[frames++]);

        while (frames < DSP_MAX_FRAMES && silent < VAD_SILENCE_FRAMES) {
            energy = read_slice(fft_in);
            extract_bands(out->bands[frames++]);
            silent = (energy < VAD_END_THRESH) ? (silent + 1U) : 0U;
        }

        // Trim trailing silent frames
        if (frames > silent) {
            frames -= silent;
        }

        // Too short (e.g., desk tap) -> ignore and keep waiting
        if (frames >= MIN_WORD_FRAMES) {
            out->magic = DSP_TEMPLATE_MAGIC;
            out->num_frames = frames;
            return true;
        }
    }
}


// DTW algorithm
// find cheapest path from (0,0) to (a->num_frames, b->num_frames)
// single frames can be stretched if needed
float audio_compare_templates_dtw(const KeywordTemplate_t *a, const KeywordTemplate_t *b) {
    float prev[DSP_MAX_FRAMES + 1];
    float curr[DSP_MAX_FRAMES + 1];

    for (uint32_t j = 0; j <= b->num_frames; j++) prev[j] = 1e9f;
    prev[0] = 0.0f;

    for (uint32_t i = 1; i <= a->num_frames; i++) {
        curr[0] = 1e9f;
        for (uint32_t j = 1; j <= b->num_frames; j++) {
            float dist = 0.0f;
            for (uint32_t k = 0; k < DSP_NUM_BANDS; k++) {
                dist += fabsf(a->bands[i - 1][k] - b->bands[j - 1][k]);     // absolute value of a - b (difference); faster than conditional branch since ARM CM4F has VABS.F32 instruction
            }
            float best = prev[j];
            if (curr[j - 1] < best) best = curr[j - 1];
            if (prev[j - 1] < best) best = prev[j - 1];
            curr[j] = dist + best;
        }
        memcpy(prev, curr, sizeof(prev));   // prev = curr; fast since sizeof(prev) = 64bit: LDRD instruction used (1 cycle) (-O3 compiler)
    }

    float total_frams = (a->num_frames + b->num_frames);
    return prev[b->num_frames] / total_frams;   // calc avg abs diff over all frames: avg cost of path
}


// Mean Squared Error (MSE) comparison
// Compares frames 1-to-1 up to the longer template (missing trailing frames treated as 0.0f)
float audio_compare_templates_mse(const KeywordTemplate_t *a, const KeywordTemplate_t *b) {
    uint32_t max_frames = (a->num_frames > b->num_frames) ? a->num_frames : b->num_frames;
    if (max_frames == 0U) {
        return 1e9f;
    }

    float sq_err_sum = 0.0f;

    for (uint32_t i = 0; i < max_frames; i++) {
        for (uint32_t k = 0; k < DSP_NUM_BANDS; k++) {
            float va = (i < a->num_frames) ? a->bands[i][k] : 0.0f;
            float vb = (i < b->num_frames) ? b->bands[i][k] : 0.0f;
            float diff = va - vb;
            sq_err_sum += diff * diff;
        }
    }

    return sq_err_sum / (float)(max_frames * DSP_NUM_BANDS);
}