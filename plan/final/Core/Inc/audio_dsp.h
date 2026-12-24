#ifndef AUDIO_DSP_H
#define AUDIO_DSP_H

#include "main.h"
#include "run_mode.h"
#include <stdint.h>
#include <stdbool.h>

#define DSP_FRAME_SIZE     2048U        // 128 ms at 16 kHz
#define DSP_MAX_FRAMES     8U           // Up to ~1.02 seconds per word
#define DSP_NUM_BANDS      60U          // 60 log-spaced frequency bands
#define DSP_TEMPLATE_MAGIC 0xA55A1234UL // unique validation code for flash memory

// Ready-to-use compressed keyword: 8 + 1920 = 1,928 bytes (fits in 2 KB Flash page)
typedef struct __attribute__((aligned(8))) {
    uint32_t magic;                                 // valid bit (unique)
    uint32_t num_frames;                            // number of frames
    float    bands[DSP_MAX_FRAMES][DSP_NUM_BANDS];  // array of frames x frequencies
} KeywordTemplate_t;

void  audio_dsp_init(void);
bool  audio_mic_start(void);
void  audio_mic_stop(void);

// Sleeps (__WFI) until speech starts, extracts CMSIS-DSP features, returns when speech ends.
// Returns false if abort_btn is pressed.
bool  audio_capture_word(KeywordTemplate_t *out);

// Returns normalized DTW distance between two templates (lower = closer match).
float audio_compare_templates_dtw(const KeywordTemplate_t *a, const KeywordTemplate_t *b);
float audio_compare_templates_mse(const KeywordTemplate_t *a, const KeywordTemplate_t *b);

#endif // AUDIO_DSP_H