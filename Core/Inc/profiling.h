#ifndef PROFILING_H
#define PROFILING_H

#include <stdint.h>

// Print SystemCoreClock in Hz and MHz
void profiling_print_clock(void);

extern uint32_t t0, active_cycles;

void profiling_init(void);

uint32_t profiling_start(void);
uint32_t profiling_stop(uint32_t start_cycles);
void     profiling_print_result(const char *label, uint32_t cycles);
float     profiling_print_energy(uint32_t cycles, int32_t type);

#endif // PROFILING_H