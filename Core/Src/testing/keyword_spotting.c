/**
 * This file spots the keyword "helloworld"
 * @file test_mics.c
 * @brief Continuous DFSDM DMA ring-buffer pipeline with VAD gating and keyword callback.
 */
#include "test_mics.h"
#include "main.h"
#include "ei_wrapper.h"
#include <stdio.h>
#include <string.h>

#define PING_PONG_SIZE          1024   // Two 512-sample halves (32 ms each at 16 kHz)
#define HALF_SIZE               512
#define INFERENCE_WINDOW        16000  // 1 second of audio at 16 kHz

// Tuning knobs
#define TARGET_KEYWORD          "helloworld"
#define CONFIDENCE_THRESHOLD    0.98f  // Raise to 0.90f if you still see false triggers
#define VAD_ENERGY_THRESHOLD    45     // Average |sample| per 32 ms slice to count as sound
#define INFERENCE_STRIDE_SLICES 8      // Run classifier every 8 slices (~256 ms)
#define COOLDOWN_MS             1000   // Minimum time between detections

static int32_t dfsdm_buffer[PING_PONG_SIZE] = {0};
static int16_t ring_buffer[INFERENCE_WINDOW] = {0};
static uint32_t write_idx = 0;
static bool buffer_filled = false;

// Continuous DC-offset tracker (scaled by 1024 -> ~64 ms time constant)
static int32_t dc_acc = 0;

// Scheduling & VAD state
static uint32_t slices_since_inference = 0;
static uint32_t voice_hangover_slices = 0;
static uint32_t last_trigger_ms = 0;

// DMA interrupt flags
static volatile bool half_ready = false;
static volatile bool full_ready = false;

void HAL_DFSDM_FilterRegConvHalfCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
    if (hdfsdm_filter == &hdfsdm1_filter0) {
        half_ready = true;
    }
}

void HAL_DFSDM_FilterRegConvCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
    if (hdfsdm_filter == &hdfsdm1_filter0) {
        full_ready = true;
    }
}

// Event handler ("software interrupt") called when the keyword is detected
static void on_helloworld_detected(float probability) {
    (void)probability;
    printf("helloworld detected\r\n");
    HAL_GPIO_TogglePin(LED_1_GPIO_Port, LED_1_Pin);
}

static void process_audio_slice(uint32_t start_idx) {
    uint32_t energy_sum = 0;

    for (uint32_t i = 0; i < HALF_SIZE; i++) {
        // 1. Extract 24-bit DFSDM sample (strip lower 8 metadata bits)
        int32_t raw = dfsdm_buffer[start_idx + i] >> 8;

        // 2. Continuous DC-offset removal (replaces full-window mean loop)
        dc_acc += raw - (dc_acc >> 10);
        int32_t centered = raw - (dc_acc >> 10);

        if (centered > 32767) centered = 32767;
        if (centered < -32768) centered = -32768;

        // 3. Store in circular ring buffer
        ring_buffer[write_idx] = (int16_t)centered;
        write_idx++;
        if (write_idx >= INFERENCE_WINDOW) {
            write_idx = 0;
            buffer_filled = true;
        }

        // 4. Accumulate slice energy for VAD
        energy_sum += (uint32_t)((centered < 0) ? -centered : centered);
    }

    // Update VAD: keep inference active for ~1 second (32 slices) after sound is heard
    uint32_t avg_energy = energy_sum / HALF_SIZE;
    if (avg_energy >= VAD_ENERGY_THRESHOLD) {
        voice_hangover_slices = 32;
    } else if (voice_hangover_slices > 0) {
        voice_hangover_slices--;
    }

    // Run sliding-window classification every ~256 ms when VAD is active
    slices_since_inference++;
    if (buffer_filled && slices_since_inference >= INFERENCE_STRIDE_SLICES) {
        slices_since_inference = 0;

        uint32_t now = HAL_GetTick();
        if (voice_hangover_slices > 0 && (now - last_trigger_ms) >= COOLDOWN_MS) {
            float prob = 0.0f;
            if (run_ei_inference_ring(ring_buffer, INFERENCE_WINDOW, write_idx,
                                      TARGET_KEYWORD, CONFIDENCE_THRESHOLD, &prob)) {
                last_trigger_ms = now;
                on_helloworld_detected(prob);
            }
        }
    }
}

bool test_mics(void) {
    printf("Listening continuously for '%s'... Hold DOWN to exit.\r\n", TARGET_KEYWORD);
    HAL_Delay(100);

    half_ready = false;
    full_ready = false;
    write_idx = 0;
    buffer_filled = false;
    dc_acc = 0;
    slices_since_inference = 0;
    voice_hangover_slices = 0;
    last_trigger_ms = 0;
    memset(ring_buffer, 0, sizeof(ring_buffer));

    if (HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, dfsdm_buffer, PING_PONG_SIZE) != HAL_OK) {
        printf("ERR: Failed to start DFSDM Filter 0 DMA\r\n");
        return false;
    }

    while (1) {
        if (half_ready) {
            half_ready = false;
            process_audio_slice(0);
        }

        if (full_ready) {
            full_ready = false;
            process_audio_slice(HALF_SIZE);
        }

        if (!HAL_GPIO_ReadPin(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
            HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0);
            return false;
        }

        __WFI();
    }

    return true;
}