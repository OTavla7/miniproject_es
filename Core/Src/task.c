#include "task.h"
#include "arm_math.h"

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <string.h>

/* ============================================================================
 * 1. PROFILING
 * ========================================================================== */

uint32_t t0, active_cycles;

void profiling_print_clock(void) {
    printf("System Clock: %lu Hz (%.1f MHz)\r\n", SystemCoreClock, (float)SystemCoreClock / 1e6f);
}

void profiling_init(void) {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; // Enable trace unit
    DWT->CYCCNT = 0U;                               // Reset cycle counter
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;            // Start cycle counter
    t0 = 0;
    active_cycles = 0;
}

uint32_t profiling_start(void) {
    return DWT->CYCCNT;
}

uint32_t profiling_stop(uint32_t start_cycles) {
    return DWT->CYCCNT - start_cycles;
}

void profiling_print_result(const char *label, uint32_t cycles) {
    float freq_mhz = (float)SystemCoreClock / 1e6f;
    float time_ms  = (float)cycles / (freq_mhz * 1000.0f);

    printf("[PROFILE] %s: %lu cycles | %.3f ms\r\n", label, (unsigned long)cycles, time_ms);
}

float profiling_print_energy(uint32_t cycles, int32_t type) {
    float freq_mhz = (float)SystemCoreClock / 1e6f;
    float time_ms  = (float)cycles / (freq_mhz * 1000.0f);
    if (type == 0) {
        float energy = time_ms / 1000.0f * 40.0f;
        printf("[PROFILE] Energy during active time: %f mJ\r\n", energy);
        return energy;
    } else {
        float energy = time_ms / 1000.0f * 0.015f;
        printf("[PROFILE] Energy during sleep time: %f mJ\r\n", energy);
        return energy;
    }
}

/* ============================================================================
 * 2. AUDIO DSP
 * ========================================================================== */

#define LOOP_AROUND_SIZE   (DSP_FRAME_SIZE * 2U)
#define DSP_PI             3.14159265358979323846f

// --- TUNING KNOBS ---
#define VAD_START_THRESH   120U   // Avg |sample| to trigger word capture
#define VAD_END_THRESH     35U    // Avg |sample| below which counts as silence
#define VAD_SILENCE_FRAMES 2U     // ~256 ms of silence ends the word (2 * 128 ms)
#define MIN_WORD_FRAMES    1U     // Ignore brief clicks/taps (< 128 ms)

extern volatile bool dfsdm_half_ready;
extern volatile bool dfsdm_full_ready;

static int32_t dfsdm_buf[LOOP_AROUND_SIZE];     // buffer to hold 2 frames: first half has 1 frame and second another using loop around
static int32_t dc_acc = 0;
#if DEBUG_MODE
static uint32_t last_energy_log_ms = 0;
#endif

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

#if DEBUG_MODE
    if (HAL_GetTick() - last_energy_log_ms >= 200U) {
        last_energy_log_ms = HAL_GetTick();
        printf("[VAD] energy_sum=%lu | avg=%lu | start_thresh=%u\r\n",
               (unsigned long)energy_sum,
               (unsigned long)(energy_sum / DSP_FRAME_SIZE),
               VAD_START_THRESH);
    }
#endif

    run_mode_timer_update();    // check sysTick/timer every 128ms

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
    // compute forward rfft
    arm_rfft_fast_f32(&fft_inst, fft_in, fft_out, 0);

    // discard phase of frequencies and compute magnitude
    arm_cmplx_mag_f32(fft_out, fft_mag, DSP_FRAME_SIZE / 2U);

    float mean = 0.0f;
    for (uint32_t b = 0; b < DSP_NUM_BANDS; b++) {
        float sum = 0.0f;
        for (uint32_t k = band_edges[b]; k < band_edges[b + 1]; k++) {
            sum += fft_mag[k];
        }
        // compute log scale of sum for better DTW difference calc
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
        while ((energy = read_slice(fft_in)) < VAD_START_THRESH) {}

        // Capture active frames until silence returns or max length reached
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
                dist += fabsf(a->bands[i - 1][k] - b->bands[j - 1][k]);     // VABS.F32 instruction on Cortex-M4F
            }
            float best = prev[j];
            if (curr[j - 1] < best) best = curr[j - 1];
            if (prev[j - 1] < best) best = prev[j - 1];
            curr[j] = dist + best;
        }
        memcpy(prev, curr, sizeof(prev));
    }

    float total_frams = (float)(a->num_frames + b->num_frames);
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

/* ============================================================================
 * 3. CONFIGURATION HANDLER
 * ========================================================================== */

const char * const cfg_keyword_names[CFG_NUM_KEYWORDS] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "second", "minute", "hour", "begin", "stop", "reset",
};

static bool is_btn_pressed(GPIO_TypeDef *port, uint16_t pin) {
    return (HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_RESET); // Active-low buttons
}

static bool save_template_to_flash(const KeywordTemplate_t *tmpl, uint32_t index, uint8_t save_mode) {
    if (index >= CFG_NUM_KEYWORDS) {
        return false;
    }

    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_PAGES,     // erase 1 page
        .Banks     = FLASH_BANK_2,              // index bank 2
        .Page      = CFG_FLASH_PAGE + index,    // index of selected page = base + offset
        .NbPages   = 1U                         // number of pages
    };
    uint32_t page_error = 0;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS); // clear error flags for page_error

    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK) {
        HAL_FLASH_Lock();
        return false;
    }

    // if save_mode==1: save data to page
    // if save_mode==0: erase page
    if (save_mode) {
        const uint8_t *src = (const uint8_t *)tmpl; // src is byte pointer
        uint32_t addr = CFG_FLASH_ADDR + (index * CFG_FLASH_PAGE_SIZE); // starting address

        // offset of 8B since STM32 flash is 64bit addressable
        for (size_t off = 0; off < sizeof(KeywordTemplate_t); off += 8U) {
            uint64_t dword = 0; // 8B that are stored in flash
            memcpy(&dword, src + off, sizeof(uint64_t)); // move tmpl to dword safely
            if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr, dword) != HAL_OK) {
                HAL_FLASH_Lock();
                return false;
            }
            addr += 8U; // increment addr 64bits
        }
    }

    HAL_FLASH_Lock();
    return true;
}

void configuration_mode_run(void) {
    printf("\r\n=== CONFIGURATION MODE ===\r\n");
    printf("Release UP + DOWN buttons to continue...\r\n");

    // LED_2 on: entered Config Mode
    HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_SET);

    // Wait until both up/down buttons released
    while (is_btn_pressed(BTN_UP_GPIO_Port, BTN_UP_Pin) || is_btn_pressed(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin));

    int8_t selected = 0;
    printf("Use LEFT/RIGHT to select word, ENTER to delete, UP to record, or DOWN to exit.\r\n");
    printf("Selected [%d/%d]: %s\r\n", (selected + 1), CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);

    while (1) {
        // LEFT Button: index to left
        if (is_btn_pressed(BTN_L_GPIO_Port, BTN_L_Pin)) {
            while (is_btn_pressed(BTN_L_GPIO_Port, BTN_L_Pin)) {}
            selected = (selected - 1 + CFG_NUM_KEYWORDS) % CFG_NUM_KEYWORDS;
            printf("Selected [%d/%d]: %s\r\n", (selected + 1), CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);
        }

        // RIGHT Button: index to right
        if (is_btn_pressed(BTN_R_GPIO_Port, BTN_R_Pin)) {
            while (is_btn_pressed(BTN_R_GPIO_Port, BTN_R_Pin)) {}
            selected = (selected + 1) % CFG_NUM_KEYWORDS;
            printf("Selected [%d/%d]: %s\r\n", (selected + 1), CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);
        }

        // ENTER Button: delete at index
        if (is_btn_pressed(BTN_ENTER_GPIO_Port, BTN_ENTER_Pin)) {
            while (is_btn_pressed(BTN_ENTER_GPIO_Port, BTN_ENTER_Pin)) {}

            if (configuration_get_template(selected) == NULL) {
                printf("No saved template for '%s' to delete.\r\n", cfg_keyword_names[selected]);
            } else if (save_template_to_flash(NULL, selected, 0)) {
                printf("Deleted '%s' template from Flash.\r\n", cfg_keyword_names[selected]);
            } else {
                printf("ERR: Flash delete failed.\r\n");
            }
        }

        // UP Button: start recording
        if (is_btn_pressed(BTN_UP_GPIO_Port, BTN_UP_Pin)) {
            while (is_btn_pressed(BTN_UP_GPIO_Port, BTN_UP_Pin)) {}

            KeywordTemplate_t tmpl;
            printf("Listening for '%s'... SPEAK NOW!\r\n", cfg_keyword_names[selected]);
            HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_SET);

            if (audio_mic_start() && audio_capture_word(&tmpl)) {
                audio_mic_stop();
                if (save_template_to_flash(&tmpl, selected, 1)) {
#if DEBUG_MODE
                    printf("Saved '%s' template (%lu frames, %u bytes) to Flash!\r\n",
                           cfg_keyword_names[selected], (unsigned long)tmpl.num_frames, (unsigned int)sizeof(tmpl));
#else
                    printf("Saved '%s' template to Flash!\r\n", cfg_keyword_names[selected]);
#endif
                } else {
                    printf("ERR: Flash save failed.\r\n");
                }
            } else {
                audio_mic_stop();
            }
            HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_RESET);
        }

        // DOWN Button: exit configuration mode
        if (is_btn_pressed(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
            while (is_btn_pressed(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {}

            // LED_2 off: exit config mode
            HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_RESET);

            printf("Exiting Config Mode.\r\n\r\n");
            return;
        }
    }
}

const KeywordTemplate_t *configuration_get_template(int32_t index) {
    if (index < 0 || index >= CFG_NUM_KEYWORDS) {
        return NULL;
    }
    const KeywordTemplate_t *rec = (const KeywordTemplate_t *)(CFG_FLASH_ADDR + (index * CFG_FLASH_PAGE_SIZE));

    // check if index is valid (magic) and frame count is in range
    if (rec->magic == DSP_TEMPLATE_MAGIC && rec->num_frames > 0U && rec->num_frames <= DSP_MAX_FRAMES) {
        return rec;
    }
    return NULL;
}

/* ============================================================================
 * 4. RUN MODE
 * ========================================================================== */

#define DTW_MATCH_THRESH 17.5f   // Tune after observing printed scores
#define CMD_BUF_MAX      16U

static const char *cmd_buf[CMD_BUF_MAX];
static uint32_t cmd_buf_len = 0;

static bool timer_running = false;
static uint32_t timer_remaining_ms = 0;
static uint32_t timer_last_tick_ms = 0;
static uint32_t timer_last_printed_sec = 0;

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
            if ((!strcmp(word, "0") || is_word(word)) && cmd_buf_len == 0) {
                printf("Invalid input! Number expected!\r\n");
            } else if (cmd_buf_len > 0U && is_word(cmd_buf[cmd_buf_len - 1])) {
                printf("Invalid input! Command expected!\r\n");
            } else {
                cmd_buf[cmd_buf_len++] = word;
                print_buffer();
            }
        } else {
            printf("[BUFFER] Full!\r\n");
        }
    } else if (!strcmp(word, "begin")) {
        if (cmd_buf_len > 0U) {     // fetch buffer and start timer (new cycle)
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
        } else if (!timer_running && timer_remaining_ms > 0U) {     // resume timer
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
    int32_t loaded_count = 0;

    // load keywords from flash: check 16 pages (240...255) in bank 2
    for (uint32_t i = 0; i < CFG_NUM_KEYWORDS; i++) {
        const KeywordTemplate_t *saved = configuration_get_template(i);
        if (saved != NULL) {
#if DEBUG_MODE
            printf("Run Mode: Loaded '%s' from Flash (%lu frames).\r\n", cfg_keyword_names[i], (unsigned long)saved->num_frames);
#endif
            loaded_count++;
        }
    }
    printf("\r\n");

    if (loaded_count == 0) {
        printf("No keyword in Flash. Hold UP + DOWN on reset to record one.\r\n");
        return;
    }

    // start microphone
    if (!audio_mic_start()) {
        printf("ERR: Mic start failed.\r\n");
        return;
    }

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

        for (uint32_t i = 0; i < CFG_NUM_KEYWORDS; i++) {
            const KeywordTemplate_t *saved = configuration_get_template(i);
            if (saved == NULL) {
                continue;
            }

            float score = audio_compare_templates_dtw(&live, saved);
            // float score = audio_compare_templates_mse(&live, saved);

            if (score < best_score) {
                best_score = score;
                best_idx = (int32_t)i;
            }
        }

        if (best_idx >= 0 && best_score < DTW_MATCH_THRESH) {
            printf(" ==> MATCH: %s (%.2f)\r\n", cfg_keyword_names[best_idx], best_score);
            handle_matched_word(cfg_keyword_names[best_idx]);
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