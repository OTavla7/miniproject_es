#include "main.h"
#include "run_mode.h"
#include "configuration_handler.h"
#include "audio_dsp.h"

#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>


// print variables
// Set to 1 to dump all 16,000 samples (takes ~8 seconds over UART)
#define RUN_MODE_PRINT_ALL_SAMPLES 0
#define RUN_MODE_PREVIEW_COUNT     256U

#define DTW_MATCH_THRESH 3.0f   // Tune after observing printed scores


void run_mode_start(void) {
    // begin configuraiton
    int32_t loaded_count = 0;

    // load keywords from flash
    for (uint32_t i = 0; i < CFG_NUM_KEYWORDS; i++) {
        const KeywordTemplate_t *saved = configuration_get_template(i);
        if (saved != NULL) {
            printf("Run Mode: Loaded '%s' from Flash (%lu frames).\r\n",
                   cfg_keyword_names[i], (unsigned long)saved->num_frames);
            loaded_count++;
        }
    }

    if (loaded_count == 0) {
        printf("No keyword in Flash. Hold UP + DOWN on reset to record one.\r\n");
        return;
    }


    printf("Run Mode: Listening (%u/%u keywords loaded)...\r\n", loaded_count, (unsigned int)CFG_NUM_KEYWORDS);

    // start microphone
    if (!audio_mic_start()) {
        printf("ERR: Mic start failed.\r\n");
        return;
    }

    // end configuration

    // start capturing and matching
    KeywordTemplate_t live;
    while (audio_capture_word(&live, BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
        float best_score = 1e9f;
        int32_t best_idx = -1;

        printf("Word (%lu frames) ->", (unsigned long)live.num_frames);
        for (uint32_t i = 0; i < CFG_NUM_KEYWORDS; i++) {
            const KeywordTemplate_t *saved = configuration_get_template(i);
            if (saved == NULL) {
                continue;
            }
            float score = audio_compare_templates(&live, saved);
            printf(" %s: %.2f |", cfg_keyword_names[i], score);
            if (score < best_score) {
                best_score = score;
                best_idx = (int32_t)i;
            }
        }

        if (best_idx >= 0 && best_score < DTW_MATCH_THRESH) {
            printf(" ==> MATCH: %s (%.2f)\r\n", cfg_keyword_names[best_idx], best_score);
            HAL_GPIO_TogglePin(LED_1_GPIO_Port, LED_1_Pin);
        } else {
            printf(" ==> NO MATCH\r\n");
        }
    }

    audio_mic_stop();
    printf("Run Mode stopped.\r\n");
}

void load_samples(void){
    
}



// void run_mode_print_saved_audio(void) {
//     printf("\r\n=== RUN MODE: FLASH AUDIO CHECK ===\r\n");

//     const KeywordFlashRecord_t *rec = configuration_get_saved_keyword();
//     if (rec == NULL) {
//         const uint32_t *raw_magic = (const uint32_t *)CFG_FLASH_START_ADDR;
//         printf("No valid audio found in Flash at 0x%08lX (raw magic: 0x%08lX).\r\n",
//                (unsigned long)CFG_FLASH_START_ADDR,
//                (unsigned long)*raw_magic);
//         printf("Hold UP + DOWN on reset to record a keyword in Config Mode.\r\n");
//         return;
//     }

//     // 1. Print all struct header fields
//     printf("Valid KeywordFlashRecord_t found at 0x%08lX (%u bytes)\r\n",
//            (unsigned long)rec,
//            (unsigned int)sizeof(KeywordFlashRecord_t));
//     printf("  magic          : 0x%08lX\r\n", (unsigned long)rec->magic);
//     printf("  sample_rate    : %lu Hz\r\n",   (unsigned long)rec->sample_rate);
//     printf("  num_samples    : %lu (%.2f s)\r\n",
//            (unsigned long)rec->num_samples,
//            (float)rec->num_samples / (float)rec->sample_rate);
//     printf("  peak_amplitude : %lu\r\n",      (unsigned long)rec->peak_amplitude);

//     // 2. Compute quick waveform statistics directly from Flash
//     int16_t min_val = 32767;
//     int16_t max_val = -32768;
//     int64_t sum = 0;
//     uint64_t abs_sum = 0;

//     for (uint32_t i = 0; i < rec->num_samples; i++) {
//         int16_t s = rec->samples[i];
//         if (s < min_val) min_val = s;
//         if (s > max_val) max_val = s;
//         sum += s;
//         abs_sum += (uint64_t)((s < 0) ? -s : s);
//     }

//     int32_t mean_val = (int32_t)(sum / (int64_t)rec->num_samples);
//     uint32_t avg_energy = (uint32_t)(abs_sum / rec->num_samples);

//     printf("  waveform stats : min=%d, max=%d, mean=%ld, avg_abs=%lu\r\n",
//            min_val, max_val, (long)mean_val, (unsigned long)avg_energy);

//     printf("  first %u samples:", (unsigned int)RUN_MODE_PREVIEW_COUNT);
//     for (uint32_t i = 0; i < RUN_MODE_PREVIEW_COUNT && i < rec->num_samples; i++) {
//         if (i % 8U == 0U) {
//             printf("\r\n    [%4lu]: ", (unsigned long)i);
//         }
//         printf("%6d ", rec->samples[i]);
//     }
//     printf("\r\n");
    
//     printf("===================================\r\n\r\n");
// }