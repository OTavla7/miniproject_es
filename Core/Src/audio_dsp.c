#include "audio_dsp.h"
#include "arm_math.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

#define LOOP_AROUND_SIZE     (DSP_FRAME_SIZE * 2U)
#define DSP_PI               3.14159265358979323846f

// --- TUNING KNOBS ---
#define VAD_START_THRESH     80U    // Minimum avg |sample| to trigger word capture
#define VAD_END_THRESH       35U    // Minimum avg |sample| below which counts as silence
#define VAD_MAX_NOISE_FLOOR  400U   // Hard cap so start_thresh never runs away
#define VAD_PRE_FRAMES       3U     // Keep frames before trigger
#define VAD_POST_FRAMES      2U     // Keep frames after energy drops
#define VAD_SILENCE_FRAMES   6U     // ~192 ms of silence ends the word
#define MIN_WORD_FRAMES      4U     // Ignore brief clicks/taps (< 128 ms)

#define VAD_PRE_RING_SIZE    (VAD_PRE_FRAMES + 1U)

extern volatile bool dfsdm_half_ready;
extern volatile bool dfsdm_full_ready;

static int32_t dfsdm_buf[LOOP_AROUND_SIZE];     // buffer to hold 2 frames: first half has 1 frame and second another using loop around
static int32_t dc_acc = 0;
static uint32_t noise_floor = 0;
#if DEBUG_MODE
static uint32_t last_energy_log_ms = 0;
#endif

static arm_rfft_fast_instance_f32 fft_inst;
static float window_fn[DSP_FRAME_SIZE];
static float pre_buf[VAD_PRE_RING_SIZE][DSP_FRAME_SIZE];
static float fft_in[DSP_FRAME_SIZE];
static float fft_out[DSP_FRAME_SIZE];
static float fft_mag[DSP_FRAME_SIZE / 2U];

// 12 log-spaced FFT bin edges covering ~250 Hz to ~7900 Hz (bin = 31.25 Hz)
static const uint16_t band_edges[DSP_NUM_BANDS + 1] = {
    8, 11, 15, 20, 27, 36, 48, 64, 85, 114, 152, 203, 255
};

// function for start_threshold (start capturing word over dynamic limit)
static uint32_t vad_start_thresh(void) {
    uint32_t t = (noise_floor * 2U) + 20U;
    return (t < VAD_START_THRESH) ? VAD_START_THRESH : t;
}

// function for end_threshold (stop capturing word under dynamic limit)
static uint32_t vad_end_thresh(void) {
    uint32_t t = noise_floor + (noise_floor / 2U) + 10U;
    return (t < VAD_END_THRESH) ? VAD_END_THRESH : t;
}


void audio_dsp_init(void) {
    // init fft struct for fft
    arm_rfft_fast_init_f32(&fft_inst, DSP_FRAME_SIZE);

    // Hamming window: non-zero edges (0.08 at ends, 1.0 at center) so edge consonants aren't zeroed out
    for (uint32_t i = 0; i < DSP_FRAME_SIZE; i++) {
        window_fn[i] = 0.55f - 0.45f * cosf(2.0f * DSP_PI * (float)i / (float)(DSP_FRAME_SIZE - 1U));
    }
}

// Wait for one 512-sample DMA slice, remove DC offset, return average amplitude
static uint32_t read_slice(float *pcm_float) {
    uint32_t start = 0;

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

    uint32_t energy_sum = 0;
    for (uint32_t i = 0; i < DSP_FRAME_SIZE; i++) {
        int32_t raw = dfsdm_buf[start + i] >> 8;    // discard channel index 8 bits
        dc_acc += raw - (dc_acc >> 10);             // adjust DC offset tracker (baseline magnitude of environment)
        int32_t centered = raw - (dc_acc >> 10);    // adjusted value from microphone

        if (pcm_float != NULL) {
            pcm_float[i] = (float)centered * window_fn[i];
        }
        energy_sum += (uint32_t)((centered < 0) ? -centered : centered);
    }

#if DEBUG_MODE
    if (HAL_GetTick() - last_energy_log_ms >= 200U) {
        last_energy_log_ms = HAL_GetTick();
        printf("[VAD] energy_sum=%lu | avg=%lu | floor=%lu | start_thresh=%lu\r\n", (unsigned long)energy_sum, (unsigned long)(energy_sum / DSP_FRAME_SIZE), (unsigned long)noise_floor, (unsigned long)vad_start_thresh());
    }
#endif

    run_mode_timer_update();    // check sysTick/timer every 32ms

    return energy_sum / DSP_FRAME_SIZE;
}

// start microphone
bool audio_mic_start(void) {
    dc_acc = 0;
    dfsdm_half_ready = false;
    dfsdm_full_ready = false;
#if DEBUG_MODE
    last_energy_log_ms = HAL_GetTick();
#endif

    // start DMA: Mic peripheral directly to memory
    if (HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, dfsdm_buf, LOOP_AROUND_SIZE) != HAL_OK) {
        return false;
    }

    // Discard first 6 slices (~192 ms) so mic startup pop & DC tracker settle
    for (uint32_t i = 0; i < 6U; i++) {
        read_slice(NULL);
    }

    // Calibrate ambient noise floor over 8 slices (~256 ms)
    noise_floor = 0;
    for (uint32_t i = 0; i < 8U; i++) {
        noise_floor += read_slice(NULL);
    }
    noise_floor /= 8U;
    if (noise_floor > VAD_MAX_NOISE_FLOOR) {
        noise_floor = VAD_MAX_NOISE_FLOOR;
    }

    return true;
}

// stop DMA/Mic connection
void audio_mic_stop(void) {
    HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0);
}

// Compute 12 volume-normalized log-energy bands via CMSIS-DSP
static void extract_bands(float out_bands[DSP_NUM_BANDS]) {
    // do fft on fft_in to get frequencies/magnitude into fft_out
    // fft_in is rubish afterwards
    // compute forward rfft (lab)
    arm_rfft_fast_f32(&fft_inst, fft_in, fft_out, 0);

    // discard phase of frequencies
    // compute magnitude in-place (lab)
    arm_cmplx_mag_f32(fft_out, fft_mag, DSP_FRAME_SIZE / 2U);

    // loops: DSP_NUM_BANDS * sizeof(fft_mag) = 12 * 256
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
    while (1) {
        memset(out, 0, sizeof(KeywordTemplate_t)); // reset out

        uint32_t energy = 0;
        uint32_t pre_idx = 0;
        uint32_t pre_count = 0;

        // Wait until voice crosses start threshold while keeping the last VAD_PRE_FRAMES slices
        // CPU in sleep mode: no fft, just microphone recording and DMA putting data into dfsdm_buf (memory)
        while ((energy = read_slice(pre_buf[pre_idx])) < vad_start_thresh()) {
            noise_floor = (noise_floor * 15U + energy) / 16U;   // calc noise_floor using past(15 frames) + curr(1 frame)

            if (noise_floor > VAD_MAX_NOISE_FLOOR) {
                noise_floor = VAD_MAX_NOISE_FLOOR;
            }

            pre_idx = (pre_idx + 1U) % VAD_PRE_RING_SIZE;   // get next pre index
            if (pre_count < VAD_PRE_FRAMES) {
                pre_count++;
            }
        }

        // Extract the stored pre-trigger frames + the triggering frame in chronological order
        uint32_t frames = 0;
        uint32_t start_slot = (pre_idx + VAD_PRE_RING_SIZE - pre_count) % VAD_PRE_RING_SIZE;
        for (uint32_t p = 0; p <= pre_count && frames < DSP_MAX_FRAMES; p++) {
            uint32_t slot = (start_slot + p) % VAD_PRE_RING_SIZE;
            memcpy(fft_in, pre_buf[slot], sizeof(fft_in));      // fft_in = pre_buf
            extract_bands(out->bands[frames++]);
        }

        // Capture active frames until silence returns or max length reached
        uint32_t active_frames = 1U;
        uint32_t silent = 0;

        while (frames < DSP_MAX_FRAMES && silent < VAD_SILENCE_FRAMES) {
            energy = read_slice(fft_in);
            extract_bands(out->bands[frames++]);
            if (energy < vad_end_thresh()) {
                silent++;
            } else {
                silent = 0U;
                active_frames++;
            }
        }

        // Trim only trailing silence beyond VAD_POST_FRAMES
        if (silent > VAD_POST_FRAMES) {
            uint32_t trim = silent - VAD_POST_FRAMES;
            if (frames > trim) {
                frames -= trim;
            }
        }

        // Too short (e.g., desk tap) -> ignore and keep waiting
        if (active_frames >= MIN_WORD_FRAMES) {
            out->magic = DSP_TEMPLATE_MAGIC;
            out->num_frames = frames;
            return true;
        }
    }
}


// DTW algorithm
// find cheapest path from (0,0) to (a->num_frames, b->num_frames)
// single frames can be stretched if needed
float audio_compare_templates(const KeywordTemplate_t *a, const KeywordTemplate_t *b) {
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

    float total_frams = (float)(a->num_frames + b->num_frames);
    return prev[b->num_frames] / total_frams;   // calc avg abs diff over all frames: avg cost of path
}