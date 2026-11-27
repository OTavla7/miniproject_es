/**
 * @file test_mics_2.c
 * @brief Audio acquisition pipeline for TinyML / Edge Impulse
 */
#include "test_mics.h"
#include "main.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

// Buffer sizes based on your TinyML architecture
#define PING_PONG_SIZE 1024       // Total DMA buffer size (two 512-sample halves)
#define HALF_SIZE 512             // 32 ms window at 16 kHz
#define INFERENCE_WINDOW 16000    // 1 second of audio at 16 kHz

// DMA ping-pong buffer (32-bit aligned for DFSDM)
int32_t dfsdm_buffer[PING_PONG_SIZE] = {0};

// Final 16-bit PCM inference buffer for VAD and Edge Impulse
int16_t inference_buffer[INFERENCE_WINDOW] = {0};
uint32_t inference_index = 0;

// DMA State Flags
volatile bool half_ready = false;
volatile bool full_ready = false;

// DMA Half-Complete Callback (First 512 samples ready)
void HAL_DFSDM_FilterRegConvHalfCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
  if (hdfsdm_filter == &hdfsdm1_filter0) { // Using filter 0 (right mic) as our mono source
    half_ready = true;
  }
}

// DMA Full-Complete Callback (Second 512 samples ready)
void HAL_DFSDM_FilterRegConvCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
  if (hdfsdm_filter == &hdfsdm1_filter0) {
    full_ready = true;
  }
}

// Helper function to shift 24-bit DFSDM to 16-bit PCM and append to the sliding window
void process_audio_slice(uint32_t start_idx) {
  for (uint32_t i = 0; i < HALF_SIZE; i++) {
    // Shift 24-bit data to 16-bit PCM
    int16_t pcm_sample = (int16_t)(dfsdm_buffer[start_idx + i] >> 8);
    
    // Append to 1-second sliding window
    inference_buffer[inference_index] = pcm_sample;
    inference_index++;

    // Wrap around if window is full (continuous sliding buffer)
    if (inference_index >= INFERENCE_WINDOW) {
      inference_index = 0; 
      // Note: In your final Edge Impulse integration, you may want to shift the 
      // array left by HALF_SIZE instead of doing a hard reset to 0, or just 
      // run the classifier here once 1 second is accumulated.
    }
  }
}

bool test_mics(void) {
  printf("Starting TinyML Audio Pipeline (Ping-Pong DMA). Hold DOWN to exit.\r\n");
  HAL_Delay(100);

  // Reset state
  half_ready = false;
  full_ready = false;
  inference_index = 0;
  memset(inference_buffer, 0, sizeof(inference_buffer));

  // Start microphone acquisition in DMA Circular Mode (mono stream using Filter 0)
  if (HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, dfsdm_buffer, PING_PONG_SIZE) != HAL_OK) {
    printf("Failed to enable filter 0\r\n");
    return false;
  }

  // Super-loop
  while (1) {
    
    // Process the first half of the Ping-Pong buffer
    if (half_ready) {
      half_ready = false;
      process_audio_slice(0); // Process indices 0 to 511
      
      // TODO: Call VAD (RMS/ZCR check) and KWS (Edge Impulse run_classifier) here
    }
    
    // Process the second half of the Ping-Pong buffer
    if (full_ready) {
      full_ready = false;
      process_audio_slice(HALF_SIZE); // Process indices 512 to 1023
      
      // TODO: Call VAD (RMS/ZCR check) and KWS (Edge Impulse run_classifier) here
    }

    // Exit on button press
    if (!HAL_GPIO_ReadPin(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
      HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0);
      return false;
    }

    // Sleep the CPU to save power until the next DMA interrupt fires
    __WFI(); 
  }

  return true;
}