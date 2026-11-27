/**
 * This file is analyzing input and recognizing between [unknown, noise, helloworld]
 * @file test_mics.c
 * @brief Mono DFSDM Ping-Pong DMA audio pipeline linked to Edge Impulse C++ wrapper.
 */
#include "test_mics.h"
#include "main.h"
#include "ei_wrapper.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

// Audio buffer configuration (16 kHz, 1-second window)
#define PING_PONG_SIZE   1024   // Total DMA buffer (two 512-sample halves)
#define HALF_SIZE        512    // 32 ms slice at 16 kHz
#define INFERENCE_WINDOW 16000  // 1 second of audio at 16 kHz

// Set to > 0 once you know your room's silence peak (e.g., 1500)
#define AMPLITUDE_THRESHOLD 0

// Raw 24-bit DFSDM data written by DMA in Circular Mode
static int32_t dfsdm_buffer[PING_PONG_SIZE] = {0};

// 16-bit PCM audio window passed to Edge Impulse
static int16_t inference_buffer[INFERENCE_WINDOW] = {0};
static uint32_t inference_index = 0;

// DMA interrupt flags
static volatile bool half_ready = false;
static volatile bool full_ready = false;

// DMA Half-Complete Callback (indices 0..511 ready)
void HAL_DFSDM_FilterRegConvHalfCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
    if (hdfsdm_filter == &hdfsdm1_filter0) {
        half_ready = true;
    }
}

// DMA Full-Complete Callback (indices 512..1023 ready)
void HAL_DFSDM_FilterRegConvCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
    if (hdfsdm_filter == &hdfsdm1_filter0) {
        full_ready = true;
    }
}

// Convert 24-bit DFSDM samples to 16-bit PCM and append to the 1-second window
static void process_audio_slice(uint32_t start_idx) {
    for (uint32_t i = 0; i < HALF_SIZE; i++) {
        // Shift 24-bit DFSDM output down to standard 16-bit signed PCM
        int32_t shifted = dfsdm_buffer[start_idx + i] >> 8;
        if (shifted > 32767) shifted = 32767;
        if (shifted < -32768) shifted = -32768;
        int16_t pcm_sample = (int16_t)shifted;

        inference_buffer[inference_index++] = pcm_sample;

        // Once 1 second (16,000 samples) is collected, check amplitude and run inference
        if (inference_index >= INFERENCE_WINDOW) {
            HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0);
            inference_index = 0;

            // 1. Compute Peak and Mean
            int32_t max_val = 0;
            int64_t sum = 0;
            for (uint32_t j = 0; j < INFERENCE_WINDOW; j++) {
                sum += inference_buffer[j];
            }
            int32_t mean_val = (int32_t)(sum / INFERENCE_WINDOW);

            // 2. Remove DC offset and find true peak
            for (uint32_t j = 0; j < INFERENCE_WINDOW; j++) {
                int32_t centered = (int32_t)inference_buffer[j] - mean_val;
                if (centered > 32767) centered = 32767;
                if (centered < -32768) centered = -32768;
                inference_buffer[j] = (int16_t)centered;

                int32_t abs_v = (centered < 0) ? -centered : centered;
                if (abs_v > max_val) max_val = abs_v;
            }

            printf("Peak: %ld | Mean (DC): %ld\r\n", (long)max_val, (long)mean_val);

            if (max_val >= AMPLITUDE_THRESHOLD) {
                run_ei_inference(inference_buffer, INFERENCE_WINDOW);
            }

            // 3. Clear stale flags and restart DMA cleanly
            half_ready = false;
            full_ready = false;
            HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, dfsdm_buffer, PING_PONG_SIZE);
            return;
        }
    }
}

bool test_mics(void) {
    printf("Starting TinyML Audio Pipeline (Edge Impulse). Hold DOWN to exit.\r\n");
    HAL_Delay(100);

    // Reset state
    half_ready = false;
    full_ready = false;
    inference_index = 0;
    memset(inference_buffer, 0, sizeof(inference_buffer));

    // Start mono microphone capture on Filter 0 in DMA Circular Mode
    if (HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, dfsdm_buffer, PING_PONG_SIZE) != HAL_OK) {
        printf("ERR: Failed to start DFSDM Filter 0 DMA\r\n");
        return false;
    }

    // Super-loop
    while (1) {
        if (half_ready) {
            half_ready = false;
            process_audio_slice(0);
        }

        if (full_ready) {
            full_ready = false;
            process_audio_slice(HALF_SIZE);
        }

        // Exit on DOWN button press
        if (!HAL_GPIO_ReadPin(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
            HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0);
            return false;
        }

        // Sleep CPU until the next DMA interrupt fires
        __WFI();
    }

    return true;
}
