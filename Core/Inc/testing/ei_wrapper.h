#ifndef EI_WRAPPER_H
#define EI_WRAPPER_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Runs the Edge Impulse model on a 16-bit PCM audio buffer and prints results.
// Returns 0 on success, or a negative error code on failure.

// int run_ei_inference(const int16_t *audio_buffer, size_t buffer_len);

bool run_ei_inference_ring(const int16_t *ring_buffer, size_t ring_size, size_t write_idx, const char *target_label, float threshold, float *out_prob);

#ifdef __cplusplus
}
#endif

#endif // EI_WRAPPER_H