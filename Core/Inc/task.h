#ifndef TASK_H
#define TASK_H

#include "main.h"
#include <stdint.h>
#include <stdbool.h>

/* ===================== Audio DSP ===================== */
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
bool  audio_capture_word(KeywordTemplate_t *out);
float audio_compare_templates_dtw(const KeywordTemplate_t *a, const KeywordTemplate_t *b);
float audio_compare_templates_mse(const KeywordTemplate_t *a, const KeywordTemplate_t *b);

/* ===================== Configuration Handler ===================== */
// Last 16 pages (32 KB) of STM32L476RG Flash (Bank 2, Pages 240..255) are used to store audios
#define CFG_FLASH_ADDR      0x080F8000UL
#define CFG_FLASH_PAGE      240U
#define CFG_FLASH_PAGE_SIZE 0x800UL
#define CFG_NUM_KEYWORDS    16

extern const char * const cfg_keyword_names[CFG_NUM_KEYWORDS];

void configuration_mode_run(void);
const KeywordTemplate_t *configuration_get_template(int32_t index);

/* ===================== Run Mode ===================== */
void run_mode_start(void);
void run_mode_timer_update(void);

/* ===================== Profiling ===================== */
extern uint32_t t0, active_cycles;

void     profiling_print_clock(void);
void     profiling_init(void);
uint32_t profiling_start(void);
uint32_t profiling_stop(uint32_t start_cycles);
void     profiling_print_result(const char *label, uint32_t cycles);
float    profiling_print_energy(uint32_t cycles, int32_t type);

#endif // TASK_H