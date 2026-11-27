// #include "ei_wrapper.h"
// #include "edge-impulse-sdk/classifier/ei_run_classifier.h"
// #include <stdio.h>

// // Pointer to the audio buffer passed from test_mics.c
// static const int16_t *current_audio_buffer = nullptr;

// // Callback used by Edge Impulse to pull chunks of audio and convert to float
// static int microphone_audio_signal_get_data(size_t offset, size_t length, float *out_ptr) {
//     numpy::int16_to_float(&current_audio_buffer[offset], out_ptr, length);
//     return 0;
// }

// extern "C" int run_ei_inference(const int16_t *audio_buffer, size_t buffer_len) {
//     if (audio_buffer == nullptr || buffer_len < EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE) {
//         return -1;
//     }

//     current_audio_buffer = audio_buffer;

//     // Set up the Edge Impulse signal structure
//     signal_t signal;
//     signal.total_length = EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;
//     signal.get_data = &microphone_audio_signal_get_data;

//     // Run the neural network
//     ei_impulse_result_t result = { 0 };
//     EI_IMPULSE_ERROR res = run_classifier(&signal, &result, false);

//     if (res != EI_IMPULSE_OK) {
//         printf("ERR: Failed to run classifier (%d)\r\n", res);
//         return -2;
//     }

//     printf("Timing: DSP %d ms, Classification %d ms\r\n", result.timing.dsp, result.timing.classification);

//     // Print probabilities for each label
//     printf("--- Neural Network Results ---\r\n");
//     for (uint16_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
//         printf("  %s: %.5f\r\n", result.classification[i].label, result.classification[i].value);
//     }

//     return 0;
// }




#include "ei_wrapper.h"
#include "edge-impulse-sdk/classifier/ei_run_classifier.h"
#include <string.h>

static const int16_t *g_ring_buffer = nullptr;
static size_t g_ring_size = 0;
static size_t g_start_idx = 0;

// Reads chronologically from the circular buffer without copying memory
static int ring_audio_signal_get_data(size_t offset, size_t length, float *out_ptr) {
    size_t idx = (g_start_idx + offset) % g_ring_size;
    size_t first_chunk = g_ring_size - idx;

    if (first_chunk >= length) {
        numpy::int16_to_float(&g_ring_buffer[idx], out_ptr, length);
    } else {
        numpy::int16_to_float(&g_ring_buffer[idx], out_ptr, first_chunk);
        numpy::int16_to_float(&g_ring_buffer[0], out_ptr + first_chunk, length - first_chunk);
    }
    return 0;
}

extern "C" bool run_ei_inference_ring(const int16_t *ring_buffer,
                                      size_t ring_size,
                                      size_t write_idx,
                                      const char *target_label,
                                      float threshold,
                                      float *out_prob) {
    if (ring_buffer == nullptr || ring_size < EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE) {
        return false;
    }

    g_ring_buffer = ring_buffer;
    g_ring_size = ring_size;
    g_start_idx = write_idx % ring_size;

    signal_t signal;
    signal.total_length = EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;
    signal.get_data = &ring_audio_signal_get_data;

    ei_impulse_result_t result = { 0 };
    if (run_classifier(&signal, &result, false) != EI_IMPULSE_OK) {
        return false;
    }

    for (uint16_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
        if (strcmp(result.classification[i].label, target_label) == 0) {
            if (out_prob != nullptr) {
                *out_prob = result.classification[i].value;
            }
            return (result.classification[i].value >= threshold);
        }
    }

    return false;
}