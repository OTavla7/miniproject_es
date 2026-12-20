# Voice-Activated Timer

## 1. Project Goal, Sensor, and Application
The goal of this project is a hands-free, voice-activated countdown timer running on an STM32L476RG. When a user's hands are occupied, spoken commands control the timer without touching the board. The selected sensor is the onboard MP34DT05-A digital microphone connected to DFSDM1 (Channel 3, Filter 0, Sinc3). With a 2 MHz clock (divider 40) and oversampling ratio 125, DFSDM outputs PCM audio at exactly 16 kHz, which gives us a usable frequency bandwidth of 0 Hz–8 kHz.

The firmware has two operating modes. In Configuration Mode (entered by holding UP + DOWN on reset), the user records up to 16 master keywords: digits *0–9*, units (*second*, *minute*, *hour*), and commands (*begin*, *stop*, *reset*). Each keyword is stored as a compressed frequency template in Bank 2 Flash (pages 240–255). In Run Mode, the board listens continuously, builds a keyword buffer from recognized words (e.g., *1*, *5*, *minute*, *begin* to start a 15-minute timer), and actuates the timer via UART console output and LED_2.

## 2. System Architecture and DSP Pipeline
To minimize CPU load, a 16 KB circular double-buffer (`dfsdm_buf[4096]`, two 2048-sample halves) is fed directly by DMA1 with raw mic data. Each half-buffer holds one 128 ms frame. Between DMA Half-Complete and Complete interrupts, the CPU sleeps via `__WFI()`. Shorter 32 ms frames proved too noisy for reliable matching and 512 ms frames were using too much memory, so 128 ms (2048 samples) was selected.

On each DMA wakeup, `read_slice()` removes the DC offset so silence sits around 0, applies a Hann window for clean frame overlapping, updates the timer via `HAL_GetTick()` and computes the average absolute amplitude of the last 128 ms as Voice Activity Detection (VAD). If energy stays below `VAD_START_THRESH` (120), FFT processing is skipped and the CPU returns to sleep. Above threshold, up to 8 frames (~1.024 s) are captured or until 2 consecutive silent frames (< 35) occur. `VAD_START_THRESH` (120) turned out to work the best for quiet surroundings. It is obvious that keyword detection using a static VAD only works in quiet rooms with this configuration, but for this task it should work well enough.

For each active frame, `extract_bands()` runs a hardware-accelerated 2048-point real FFT (`arm_rfft_fast_f32`) and magnitude computation (`arm_cmplx_mag_f32`) from ARM CMSIS-DSP, which is optimized for the Cortex-M4F FPU. `arm_rfft_fast_f32` is better suited here than complex FFT functions since the microphone only returns real values. The 1024 frequency bins (250 Hz–7992 Hz) are compressed into 60 logarithmically spaced bands (approximating human Mel perception) via `logf(1 + sum)` and mean-subtracted for volume invariance. Storing 8 frames × 60 floats + 8 bytes metadata requires 1,928 bytes, fitting cleanly into one 2 KB STM32 Flash page per keyword.

## 3. Processing Algorithms and Reasoning
Once a live word is captured, it is compared against all (up to 16) Flash templates using two algorithms:

- **Mean Squared Error (MSE):** Compares the diagonal of frames $((1,1),(2,2),\dots,(\max(N_a,N_b),\max(N_a,N_b)))$, summing squared differences across all 60 bands (missing trailing frames are padded with 0). Complexity is $O(N \cdot 60)$. It is fast but assumes identical word length and exact start/stop alignment, reducing accuracy when speaking speed varies.
- **Dynamic Time Warping (DTW):** DTW uses Dynamic programming to find the minimum-cost path from $(0, 0)$ to $(N_a, N_b)$ by allowing frames to map flexibly accross time (Fig. 1, right). At each grid cell $(i,j)$, it computes the L1 band distance (`fabsf`, single-cycle `VABS.F32` instruction) and adds the lowest cost from its three neighboring predecessors (`prev[j]`, `curr[j - 1]`, or `prev[j - 1]`). To save RAM, only two working rows (`prev`, `curr`) are kept instead of the full matrix. Complexity is $O(N_a \cdot N_b \cdot 60)$. Because DTW stretches or compresses time to absorb speaking-speed differences and trigger shifts, it achieves much higher recognition accuracy.

## 4. Performance Profiling (80 MHz Clock)
Assuming 80 MHz on the Cortex-M4 hardware cycle counter (`DWT->CYCCNT`), total cycles cover 1 entire word capture and matching period, 8 frames per keyword, and 16 stored master keywords.

| Algorithm | Active Cycles | A. Time | Sleep Cycles | S. Time | Total Cycles | T. Time |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| **(MSE)** | 2,447,062 | 30.588 ms | 80,113,009 | 1001.413 ms | 82,560,071 | 1032.001 ms |
| **(DTW)** | 2,960,984 | 37.012 ms | 80,112,995 | 1001.412 ms | 83,073,979 | 1038.425 ms |

In isolated comparison benchmarks, DTW takes ~3× longer than MSE due to its 2D grid search. Across the full pipeline, DTW adds only 513,922 cycles (+21.0%) because FFT extraction and per-sample preprocessing in `read_slice()` (DC offset removal, Hann windowing, and VAD energy calculation) dominate active time.

## 5. Energy Consumption Evaluation
Assuming $f_{\text{clk}} = 80\text{ MHz}$, active power is $P_{\text{active}} = 0.5\text{ mW/MHz} \times 80\text{ MHz} = \mathbf{40\text{ mW}}$, and sleep power is $P_{\text{sleep}} = \mathbf{15\text{ }\mu\text{W}}$ ($0.015\text{ mW}$). Energy is computed as $E = P \cdot t$.

| Algorithm | Active Duty | Sleep Time | $E_{\text{active}}$ | $E_{\text{sleep}}$ | $E_{\text{total}}$ / Period | Active Share |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| **MSE** | 2.96% | 1001.413 ms | 1.224 mJ | 0.015 mJ | 1.239 mJ | 98.79% |
| **DTW** | 3.56% | 1001.412 ms | 1.480 mJ | 0.015 mJ | 1.496 mJ | 99.00% |

Although the CPU sleeps for ~96.4% of the 1.04 s word-capture period, active processing consumes >98.7% of total energy. Without DMA and `__WFI()`, staying active for 1.038 s would consume 41.54 mJ. Thus sleep mode reduces energy by **96.4%**. DTW increases total energy per spoken word by only 0.257 mJ (+20.7%), making DTW the better choice for reliable voice control.

---

## 6. Core Processing Algorithm Snippets (C)

**Snippet 1: Mean Squared Error — `audio_compare_templates2()` (11 lines)**
```c
float sq_err_sum = 0.0f;
uint32_t max_frames = (a->num_frames > b->num_frames) ? a->num_frames : b->num_frames;
for (uint32_t i = 0; i < max_frames; i++) {
    for (uint32_t k = 0; k < DSP_NUM_BANDS; k++) {
        float va = (i < a->num_frames) ? a->bands[i][k] : 0.0f;
        float vb = (i < b->num_frames) ? b->bands[i][k] : 0.0f;
        float diff = va - vb;
        sq_err_sum += diff * diff;
    }
}
return sq_err_sum / (float)(max_frames * DSP_NUM_BANDS);
```

**Snippet 2: Dynamic Time Warping — `audio_compare_templates()` (12 lines)**
```c
for (uint32_t i = 1; i <= a->num_frames; i++) {
    curr[0] = 1e9f;
    for (uint32_t j = 1; j <= b->num_frames; j++) {
        float dist = 0.0f;
        for (uint32_t k = 0; k < DSP_NUM_BANDS; k++)
            dist += fabsf(a->bands[i - 1][k] - b->bands[j - 1][k]);
        float best = prev[j];
        if (curr[j - 1] < best) best = curr[j - 1];
        if (prev[j - 1] < best) best = prev[j - 1];
        curr[j] = dist + best;
    }
    memcpy(prev, curr, sizeof(prev));
}
```