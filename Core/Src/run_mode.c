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


    printf("Run Mode: Listening (%u/%d keywords loaded)...\r\n", loaded_count, CFG_NUM_KEYWORDS);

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