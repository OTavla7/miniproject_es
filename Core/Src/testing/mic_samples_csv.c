/**
 * This file reads microphone inputs and creates frequency samples for csv analysis
 * @file test_mics.c
 * @brief Audio acquisition pipeline with data visualization output.
 */
#include "test_mics.h"
#include "main.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define PING_PONG_SIZE 1024       
#define HALF_SIZE 512             
#define INFERENCE_WINDOW 16000    

// Where the raw 24-bit hardware data is stored by the DMA
int32_t dfsdm_buffer[PING_PONG_SIZE] = {0};

// Where the transformed 16-bit PCM audio is stored for analysis
int16_t inference_buffer[INFERENCE_WINDOW] = {0};
uint32_t inference_index = 0;

volatile bool half_ready = false;
volatile bool full_ready = false;

void HAL_DFSDM_FilterRegConvHalfCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
  if (hdfsdm_filter == &hdfsdm1_filter0) half_ready = true;
}

void HAL_DFSDM_FilterRegConvCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
  if (hdfsdm_filter == &hdfsdm1_filter0) full_ready = true;
}

void process_audio_slice(uint32_t start_idx) {
  for (uint32_t i = 0; i < HALF_SIZE; i++) {
    // FORMAT TRANSFORMATION: Shift 24-bit DFSDM data to standard 16-bit PCM
    int16_t pcm_sample = (int16_t)(dfsdm_buffer[start_idx + i] >> 8);
    
    inference_buffer[inference_index] = pcm_sample;
    inference_index++;
    if (inference_index >= INFERENCE_WINDOW) inference_index = 0; 
  }
}

bool test_mics(void) {
  printf("Starting Audio Capture. Printing samples every 2 seconds...\r\n");
  HAL_Delay(100);

  half_ready = false;
  full_ready = false;
  inference_index = 0;
  uint32_t last_print_time = HAL_GetTick();

  if (HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, dfsdm_buffer, PING_PONG_SIZE) != HAL_OK) {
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

    // PRINT SNAPSHOT EVERY 2 SECONDS
    if (HAL_GetTick() - last_print_time > 2000) {
      last_print_time = HAL_GetTick();
      
      printf("--- Raw Audio Snapshot (50 samples) ---\r\n");
      // Print the first 50 samples of the most recent data
      for(int i = 0; i < 1600; i++) {
          printf("%d\r\n", inference_buffer[i]);
      }
      printf("---------------------------------------\r\n");
    }

    // Exit on button DOWN press
    if (!HAL_GPIO_ReadPin(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
      HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0);
      return false;
    }
  }
  return true;
}