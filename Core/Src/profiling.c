#include "profiling.h"
#include "main.h"
#include <stdio.h>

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