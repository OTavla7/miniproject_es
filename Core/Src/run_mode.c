#include "main.h"
#include "run_mode.h"
#include "configuration_handler.h"
#include "audio_dsp.h"
#include "profiling.h"

#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>

#define DTW_MATCH_THRESH 17.5f   // Tune after observing printed scores
#define CMD_BUF_MAX      16U

static const char *cmd_buf[CMD_BUF_MAX];
static uint32_t cmd_buf_len = 0;

static bool timer_running = false;
static uint32_t timer_remaining_ms = 0;
static uint32_t timer_last_tick_ms = 0;
static uint32_t timer_last_printed_sec = 0;

#if PROFILING
extern uint32_t t0;
#endif


static bool is_digit_word(const char *word) {
    return (word[0] >= '0' && word[0] <= '9' && word[1] == '\0');
}

static bool is_command(const char *word) {
    return (!strcmp(word, "begin") || !strcmp(word, "stop") || !strcmp(word, "reset"));
}

static bool is_word(const char *word) {
    return (!strcmp(word, "second") || !strcmp(word, "minute") || !strcmp(word, "hour"));
}

static uint32_t parse_buffer_ms(void) {
    uint32_t current_val = 0;

    for (uint32_t i = 0; i < cmd_buf_len; i++) {
        const char *tok = cmd_buf[i];

        if (is_digit_word(tok)) {
            current_val = (current_val * 10U) + (uint32_t)(tok[0] - '0');
        } else if (!strcmp(tok, "minute")) {
            current_val = current_val * 60U;
        } else if (!strcmp(tok, "hour")) {
            current_val = current_val * 3600U;
        }
    }

    return current_val;
}

static void print_buffer(void) {
    printf("[BUFFER] (%lu):", (unsigned long)cmd_buf_len);
    for (uint32_t i = 0; i < cmd_buf_len; i++) {
        printf(" %s", cmd_buf[i]);
    }
    printf("\r\n");
}

void run_mode_timer_update(void) {
    if (!timer_running) {
        return;
    }

    uint32_t now = HAL_GetTick();
    uint32_t elapsed = now - timer_last_tick_ms;
    timer_last_tick_ms = now;

    if (elapsed >= timer_remaining_ms) {
        timer_remaining_ms = 0;
        timer_running = false;
        printf("[TIMER] DONE!\r\n");
        HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_RESET);
    } else {
        timer_remaining_ms -= elapsed;
        uint32_t sec_left = (timer_remaining_ms + 999U) / 1000U;    // integer arithmetic
        if (sec_left != timer_last_printed_sec) {                   // only print about every second
            timer_last_printed_sec = sec_left;
            printf("[TIMER] %lu s remaining\r\n", (unsigned long)sec_left);
        }
    }
}

static void handle_matched_word(const char *word) {
    if (!is_command(word)) {
        if (cmd_buf_len < CMD_BUF_MAX) {
            if ((!strcmp(word, "0") || is_word(word)) && cmd_buf_len == 0){
                printf("Invalid input! Number expected!\r\n");
            }
            else if (is_word(cmd_buf[cmd_buf_len-1])){
                printf("Invalid input! Command expected!\r\n");
            }
            else{
                cmd_buf[cmd_buf_len++] = word;
                print_buffer();
            }
        } else {
            printf("[BUFFER] Full!\r\n");
        }
    } else if (!strcmp(word, "begin")) {
        if (cmd_buf_len > 0U) {     // fetch buffer and start buffer (new cycle)
            uint32_t sec = parse_buffer_ms();
            cmd_buf_len = 0;
            
            if (sec > 0U) {
                timer_remaining_ms = sec * 1000U;
                timer_last_tick_ms = HAL_GetTick();
                timer_last_printed_sec = sec;
                timer_running = true;
                HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_SET);
                printf("[TIMER] Started for %lu s\r\n", (unsigned long)sec);
            } else {
                printf("[TIMER] Invalid duration (0 s)\r\n");
            }
        } else if (!timer_running && timer_remaining_ms > 0U) {     // restart timer
            timer_last_tick_ms = HAL_GetTick();
            timer_running = true;
            
            HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_SET);
            printf("[TIMER] Resumed (%lu s remaining)\r\n", (unsigned long)((timer_remaining_ms + 999U) / 1000U));
        } else {        // cannot start timer
            printf("[TIMER] Buffer empty.\r\n");
        }
    } else if (!strcmp(word, "stop")) {
        if (timer_running) {
            run_mode_timer_update();
            timer_running = false;

            HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_RESET);
            printf("[TIMER] Stopped (%lu s remaining)\r\n", (unsigned long)((timer_remaining_ms + 999U) / 1000U));
        } else {
            printf("[TIMER] Not running.\r\n");
        }
    } else if (!strcmp(word, "reset")) {
        // reset timer variables, buffer index
        cmd_buf_len = 0;
        timer_running = false;
        timer_remaining_ms = 0;
        timer_last_printed_sec = 0;

        HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_RESET);
        printf("[TIMER] Restarted (buffer cleared, timer reset).\r\n");
    }
}

void run_mode_start(void) {
    // begin configuraiton
    int32_t loaded_count = 0;

    // load keywords from flash: check 16 pages (240...255) in bank 2
    for (uint32_t i = 0; i < CFG_NUM_KEYWORDS; i++) {
        const KeywordTemplate_t *saved = configuration_get_template(i);
        if (saved != NULL) {
            # if DEBUG_MODE
            printf("Run Mode: Loaded '%s' from Flash (%lu frames).\r\n", cfg_keyword_names[i], (unsigned long)saved->num_frames);
            # else
            // printf("['%s'], ", cfg_keyword_names[i]);
            # endif
            loaded_count++;
        }
    }
    printf("\r\n");

    if (loaded_count == 0) {
        printf("No keyword in Flash. Hold UP + DOWN on reset to record one.\r\n");
        return;
    }


    // printf("Run Mode: Listening (%u/%d keywords loaded)...\r\n", loaded_count, CFG_NUM_KEYWORDS);

    // start microphone
    if (!audio_mic_start()) {
        printf("ERR: Mic start failed.\r\n");
        return;
    }

    // end configuration

    // start capturing and matching
    KeywordTemplate_t live;

#if PROFILING
    profiling_init();
    t0 = profiling_start();
    uint32_t total_cycles = t0;
#endif
    while (audio_capture_word(&live)) {
        float best_score = 1e9f;
        int32_t best_idx = -1;

        // printf("Word (%lu frames) ->", (unsigned long)live.num_frames);
        for (uint32_t i = 0; i < CFG_NUM_KEYWORDS; i++) {
            const KeywordTemplate_t *saved = configuration_get_template(i);
            if (saved == NULL) {
                continue;
            }
#if DEBUG_MODE
            // printf("Num frames: live=%lu, saved=%lu \n", (unsigned long)live.num_frames, (unsigned long)saved->num_frames);
#endif

            float score = audio_compare_templates_dtw(&live, saved);
            // float score = audio_compare_templates_mse(&live, saved);


#if DEBUG_MODE
            printf(" %s: %.2f |", cfg_keyword_names[i], score);
#endif
            if (score < best_score) {
                best_score = score;
                best_idx = (int32_t)i;
            }
        }

        if (best_idx >= 0 && best_score < DTW_MATCH_THRESH) {
            printf(" ==> MATCH: %s (%.2f)\r\n", cfg_keyword_names[best_idx], best_score);
            // HAL_GPIO_TogglePin(LED_1_GPIO_Port, LED_1_Pin);
            handle_matched_word(cfg_keyword_names[best_idx]); // new
        } else {
            printf(" ==> NO MATCH\r\n");
        }
#if PROFILING
        active_cycles += profiling_stop(t0);
        total_cycles = profiling_stop(total_cycles);
        profiling_print_result("active_cycles", active_cycles);
        profiling_print_result("total_cycles", total_cycles);
        float energy = profiling_print_energy(active_cycles, 0);
        energy += profiling_print_energy(total_cycles - active_cycles, 1);
        printf("[PROFILE] Total energy %f mJ\r\n", energy);
        break;
#endif
    }

    audio_mic_stop();
    printf("Run Mode stopped.\r\n");
}