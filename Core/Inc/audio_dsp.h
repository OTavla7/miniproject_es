#ifndef AUDIO_DSP_H
#define AUDIO_DSP_H

#include "main.h"
#include <stdint.h>
#include <stdbool.h>

#define DSP_FRAME_SIZE     512U   // 32 ms at 16 kHz
#define DSP_MAX_FRAMES     32U    // Up to ~1.0 second per word
#define DSP_NUM_BANDS      12U    // 12 log-spaced frequency bands
#define DSP_TEMPLATE_MAGIC 0xA55A1234UL

// Ready-to-use compressed keyword: 8 + 1536 = 1,544 bytes (multiple of 8, fits in 1 Flash page)
typedef struct __attribute__((aligned(8))) {
    uint32_t magic;
    uint32_t num_frames;
    float    bands[DSP_MAX_FRAMES][DSP_NUM_BANDS];
} KeywordTemplate_t;

void  audio_dsp_init(void);
bool  audio_mic_start(void);
void  audio_mic_stop(void);

// Sleeps (__WFI) until speech starts, extracts CMSIS-DSP features, returns when speech ends.
// Returns false if abort_btn is pressed.
bool  audio_capture_word(KeywordTemplate_t *out, GPIO_TypeDef *abort_port, uint16_t abort_pin);

// Returns normalized DTW distance between two templates (lower = closer match).
float audio_compare_templates(const KeywordTemplate_t *a, const KeywordTemplate_t *b);

#endif // AUDIO_DSP_H