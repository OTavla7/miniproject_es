#include "audio_dsp.h"
#include "arm_math.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

#define PING_PONG_SIZE     (DSP_FRAME_SIZE * 2U)
#define DSP_PI             3.14159265358979323846f

// --- TUNING KNOBS ---
#define VAD_START_THRESH   60U    // Avg |sample| to trigger word capture
#define VAD_END_THRESH     35U    // Avg |sample| below which counts as silence
#define VAD_SILENCE_FRAMES 7U     // ~224 ms of silence ends the word
#define MIN_WORD_FRAMES    4U     // Ignore brief clicks/taps (< 128 ms)

extern volatile bool dfsdm_half_ready;
extern volatile bool dfsdm_full_ready;

static int32_t dfsdm_buf[PING_PONG_SIZE];
static int32_t dc_acc = 0;
static uint32_t noise_floor = 0;
static uint32_t last_energy_log_ms = 0;

static arm_rfft_fast_instance_f32 fft_inst;
static float hann_win[DSP_FRAME_SIZE];
static float fft_in[DSP_FRAME_SIZE];
static float fft_out[DSP_FRAME_SIZE];
static float fft_mag[DSP_FRAME_SIZE / 2U];

// 12 log-spaced FFT bin edges covering ~250 Hz to ~7900 Hz (bin = 31.25 Hz)
static const uint16_t band_edges[DSP_NUM_BANDS + 1] = {
    8, 11, 15, 20, 27, 36, 48, 64, 85, 114, 152, 203, 255
};


// Overrides the legacy CMSIS v4 assembly object inside libarm_cortexM4lf_math.a
// so GCC 14.3.1 links cleanly with Thumb metadata.
void arm_bitreversal_32(uint32_t *pSrc, const uint16_t bitRevLen, const uint16_t *pBitRevTab) {
    for (uint32_t i = 0; i < bitRevLen; i += 2U) {
        uint32_t a = pBitRevTab[i] >> 2;
        uint32_t b = pBitRevTab[i + 1U] >> 2;

        uint32_t tmp = pSrc[a];
        pSrc[a] = pSrc[b];
        pSrc[b] = tmp;

        tmp = pSrc[a + 1U];
        pSrc[a + 1U] = pSrc[b + 1U];
        pSrc[b + 1U] = tmp;
    }
}



void audio_dsp_init(void) {
    // init fft struct for fft
    arm_rfft_fast_init_f32(&fft_inst, DSP_FRAME_SIZE);
    
    // initialization of hann_win array (bell curved, 0 at ends)
    for (uint32_t i = 0; i < DSP_FRAME_SIZE; i++) {
        hann_win[i] = 0.5f * (1.0f - cosf(2.0f * DSP_PI * (float)i / (float)(DSP_FRAME_SIZE - 1U)));
    }
}

// Wait for one 512-sample DMA slice, remove DC offset, return average amplitude
static bool read_slice(float *pcm_float, uint32_t *out_avg_energy, GPIO_TypeDef *abort_port, uint16_t abort_pin) {
    uint32_t start = 0;

    while (1) {
        if (abort_port != NULL && HAL_GPIO_ReadPin(abort_port, abort_pin) == GPIO_PIN_RESET) {
            return false;
        }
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
        int32_t raw = dfsdm_buf[start + i] >> 8; // discard channel index
        dc_acc += raw - (dc_acc >> 10); // adjust DC offset tracker (baseline magnitude of environment)
        int32_t centered = raw - (dc_acc >> 10); // adjusted value from microphone

        if (pcm_float != NULL) {
            pcm_float[i] = (float)centered * hann_win[i]; // converts slice into bell shaped window with function: 0.5(1-cos(2pix/511))
        }
        energy_sum += (uint32_t)((centered < 0) ? -centered : centered);
    }

    if (out_avg_energy != NULL) {
        *out_avg_energy = energy_sum / DSP_FRAME_SIZE;

        # if DEBUG_MODE
        uint32_t now = HAL_GetTick();
        if (now - last_energy_log_ms >= 200U) {
            last_energy_log_ms = now;
            uint32_t start_thresh = (noise_floor * 2U) + 20U;
            if (start_thresh < VAD_START_THRESH) start_thresh = VAD_START_THRESH;
            printf("[VAD] energy_sum=%d | avg=%d | floor=%d | start_thresh=%d\r\n", energy_sum, *out_avg_energy, noise_floor,start_thresh);
        }
        # endif
    }
    return true;
}

// start microphone
bool audio_mic_start(void) {
    dc_acc = 0;
    dfsdm_half_ready = false;
    dfsdm_full_ready = false;
    last_energy_log_ms = HAL_GetTick();

    // start DMA
    if (HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, dfsdm_buf, PING_PONG_SIZE) != HAL_OK) {
        return false;
    }

    // Discard first 4 slices (~128 ms) so mic startup pop & DC tracker settle
    for (uint32_t i = 0; i < 4U; i++) {
        read_slice(NULL, NULL, NULL, 0);
    }

    // Calibrate ambient noise floor over 8 slices (~256 ms)
    uint32_t floor_sum = 0;
    for (uint32_t i = 0; i < 8U; i++) {
        uint32_t slice_energy = 0;
        read_slice(NULL, &slice_energy, NULL, 0);
        floor_sum += slice_energy;
    }
    noise_floor = floor_sum / 8U;
    return true;
}

// stop microphone
void audio_mic_stop(void) {
    HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0);
}

// Compute 12 volume-normalized log-energy bands via CMSIS-DSP
static void extract_bands(float out_bands[DSP_NUM_BANDS]) {
    // do fft on fft_in to get frequencies/magnitude into fft_out
    // fft_in is rubish afterwards
    arm_rfft_fast_f32(&fft_inst, fft_in, fft_out, 0);
    // discard phase of frequencies
    arm_cmplx_mag_f32(fft_out, fft_mag, DSP_FRAME_SIZE / 2U);

    float mean = 0.0f;
    for (uint32_t b = 0; b < DSP_NUM_BANDS; b++) {
        float sum = 0.0f;
        for (uint32_t k = band_edges[b]; k < band_edges[b + 1]; k++) {
            sum += fft_mag[k];
        }
        out_bands[b] = logf(1.0f + sum);
        mean += out_bands[b];
    }

    mean /= (float)DSP_NUM_BANDS;
    for (uint32_t b = 0; b < DSP_NUM_BANDS; b++) {
        out_bands[b] -= mean;
    }
}

bool audio_capture_word(KeywordTemplate_t *out, GPIO_TypeDef *abort_port, uint16_t abort_pin) {
    memset(out, 0, sizeof(KeywordTemplate_t)); // reset out

    while (1) {
        uint32_t energy = 0;
        uint32_t start_thresh = (noise_floor * 2U) + 20U;
        if (start_thresh < VAD_START_THRESH) start_thresh = VAD_START_THRESH;
        uint32_t end_thresh = noise_floor + (noise_floor / 2U) + 10U;
        if (end_thresh < VAD_END_THRESH) end_thresh = VAD_END_THRESH;

        // Wait until voice crosses start threshold 
        // CPU in level 1 low power mode: no fft, just microphone recording (data into buffer), buffer cleanup, energy calculation
        do {
            if (!read_slice(fft_in, &energy, abort_port, abort_pin)) {
                return false;
            }
            if (energy < start_thresh) {
                noise_floor = (noise_floor * 15U + energy) / 16U;
                start_thresh = (noise_floor * 2U) + 20U;
                if (start_thresh < VAD_START_THRESH) start_thresh = VAD_START_THRESH;
                end_thresh = noise_floor + (noise_floor / 2U) + 10U;
                if (end_thresh < VAD_END_THRESH) end_thresh = VAD_END_THRESH;
            }
        } while (energy < start_thresh);

        // Capture active frames until silence returns or max length reached
        // enteres here if mic hear sound above threshold
        uint32_t frames = 0;
        uint32_t silent = 0;
        extract_bands(out->bands[frames++]);

        while (frames < DSP_MAX_FRAMES && silent < VAD_SILENCE_FRAMES) {
            if (!read_slice(fft_in, &energy, abort_port, abort_pin)) {
                return false;
            }
            extract_bands(out->bands[frames++]);
            silent = (energy < end_thresh) ? (silent + 1U) : 0U;
        }

        // If background noise suddenly rose and maxed out the buffer, adapt noise_floor up
        if (frames == DSP_MAX_FRAMES && silent == 0U) {
            noise_floor = (noise_floor + energy) / 2U;
        }

        // Trim trailing silent frames
        if (frames > silent) {
            frames -= silent;
        }

        if (frames >= MIN_WORD_FRAMES) {
            out->magic = DSP_TEMPLATE_MAGIC;
            out->num_frames = frames;
            return true;
        }
        // Too short (e.g., desk tap) -> ignore and keep waiting
    }
}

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
                dist += fabsf(a->bands[i - 1][k] - b->bands[j - 1][k]);
            }
            float best = prev[j];
            if (curr[j - 1] < best) best = curr[j - 1];
            if (prev[j - 1] < best) best = prev[j - 1];
            curr[j] = dist + best;
        }
        memcpy(prev, curr, sizeof(prev));
    }

    return prev[b->num_frames] / (float)(a->num_frames + b->num_frames);
}