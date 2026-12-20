# System clock check from main.c:
# MSI Range 6 = 4 MHz
# PLLM = 1, PLLN = 40, PLLR = 2 -> SYSCLK = 4 * 40 / 2 = 80 MHz
# Also verify from user profiling numbers:
# 8023602 / 100.295e-3 = 80,000,020 Hz -> 80 MHz!
f_clk = 80e6

# DFSDM sample rate check from main.c:
# OutputClock.Selection = SYSTEM (80 MHz), Divider = 40 -> CKOUT = 2 MHz
# Sinc3, Oversampling = 125, IntOversampling = 1 -> fs = 2,000,000 / 125 = 16,000 Hz (16 kHz)
fs = 80e6 / 40 / 125
print(f"Sample rate: {fs} Hz")

# Frame size: 2048 samples -> 2048 / 16000 = 0.128 s = 128 ms
# Buffer size: LOOP_AROUND_SIZE = 2048 * 2 = 4096 int32_t = 16,384 bytes = 16 KB
# FFT bins: 1024 (bin width = 16000 / 2048 = 7.8125 Hz)
# Bands: 60 log-spaced bands (bins 32 to 1023 -> 250 Hz to 7992.1875 Hz)
# Max frames: 8 frames (~1.024 s)
# KeywordTemplate_t size: magic (4B) + num_frames (4B) + float bands[8][60] (8*60*4 = 1920B) = 1928 bytes (fits in 2KB = 2048B flash page)

# Profiling results given by user (full word capture + feature extraction + comparison against up to 16 templates):
dtw_active_cyc = 8023602
dtw_total_cyc  = 88110970
dtw_sleep_cyc  = dtw_total_cyc - dtw_active_cyc

mse_active_cyc = 7268687
mse_total_cyc  = 87356053
mse_sleep_cyc  = mse_total_cyc - mse_active_cyc

dtw_t_active = dtw_active_cyc / f_clk # s
dtw_t_total  = dtw_total_cyc / f_clk  # s
dtw_t_sleep  = dtw_sleep_cyc / f_clk  # s

mse_t_active = mse_active_cyc / f_clk # s
mse_t_total  = mse_total_cyc / f_clk  # s
mse_t_sleep  = mse_sleep_cyc / f_clk  # s

print(f"DTW: active={dtw_t_active*1000:.3f} ms, sleep={dtw_t_sleep*1000:.3f} ms, total={dtw_t_total*1000:.3f} ms, duty={dtw_t_active/dtw_t_total*100:.2f}%")
print(f"MSE: active={mse_t_active*1000:.3f} ms, sleep={mse_t_sleep*1000:.3f} ms, total={mse_t_total*1000:.3f} ms, duty={mse_t_active/mse_t_total*100:.2f}%")
print(f"Diff active cycles (DTW - MSE): {dtw_active_cyc - mse_active_cyc} cycles ({(dtw_t_active - mse_t_active)*1000:.3f} ms)")

# Energy calculations (from project sheet):
# Active power: 0.5 mW/MHz * 80 MHz = 40 mW = 0.040 W
# Sleep power: 15 uW = 0.015 mW = 15e-6 W
P_active = 0.5e-3 * 80 # W = 40 mW
P_sleep  = 15e-6       # W = 15 uW

dtw_E_active = P_active * dtw_t_active # J
dtw_E_sleep  = P_sleep  * dtw_t_sleep  # J
dtw_E_total  = dtw_E_active + dtw_E_sleep

mse_E_active = P_active * mse_t_active # J
mse_E_sleep  = P_sleep  * mse_t_sleep  # J
mse_E_total  = mse_E_active + mse_E_sleep

print(f"\nDTW Energy: E_active = {dtw_E_active*1e3:.4f} mJ ({dtw_E_active*1e6:.2f} uJ), E_sleep = {dtw_E_sleep*1e6:.2f} uJ ({dtw_E_sleep*1e3:.5f} mJ), E_total = {dtw_E_total*1e3:.4f} mJ")
print(f"DTW Active share: {dtw_E_active/dtw_E_total*100:.2f}%, Sleep share: {dtw_E_sleep/dtw_E_total*100:.2f}%")
print(f"MSE Energy: E_active = {mse_E_active*1e3:.4f} mJ ({mse_E_active*1e6:.2f} uJ), E_sleep = {mse_E_sleep*1e6:.2f} uJ ({mse_E_sleep*1e3:.5f} mJ), E_total = {mse_E_total*1e3:.4f} mJ")
print(f"MSE Active share: {mse_E_active/mse_E_total*100:.2f}%, Sleep share: {mse_E_sleep/mse_E_total*100:.2f}%")
print(f"Energy reduction (MSE vs DTW): {(dtw_E_total - mse_E_total)/dtw_E_total*100:.2f}% ({(dtw_E_total - mse_E_total)*1e3:.4f} mJ)")

# Also check no-sleep baseline (if CPU stayed active for entire total_t):
dtw_E_nosleep = P_active * dtw_t_total
mse_E_nosleep = P_active * mse_t_total
print(f"No-sleep baseline: DTW={dtw_E_nosleep*1e3:.2f} mJ (sleep saves {(1 - dtw_E_total/dtw_E_nosleep)*100:.2f}%), MSE={mse_E_nosleep*1e3:.2f} mJ (sleep saves {(1 - mse_E_total/mse_E_nosleep)*100:.2f}%)")

# Operation counts (for N=2048, B=60, Na=Nb=8, K=16 templates):
N = 2048
B = 60
F = 8 # max frames
K = 16 # keywords

ops_read_slice = 9 * N + 1 # 18,433
ops_extract_bands = int(2.5 * N * 11) + 2 * N + (1023 - 32) + 4 * B + 1 # 56320 + 4096 + 991 + 240 + 1 = 61,648
ops_dtw_1 = F * F * (3 * B + 3) + 3 # 11,715
ops_mse_1 = 3 * F * B + 5           # 1,445

ops_dtw_16 = K * ops_dtw_1 # 187,440
ops_mse_16 = K * ops_mse_1 # 23,120

# Total pipeline ops for an 8-frame word (8 read_slice + 8 extract_bands + 16 comparisons):
# Note: in total_cycles ~ 1101 ms = ~8.6 frames (e.g., 8 frames + overhead, or 6 frames + 2 trailing silence frames = 8 frames read_slice + 8 extract_bands)
ops_pipeline_dtw = 8 * (ops_read_slice + ops_extract_bands) + ops_dtw_16
ops_pipeline_mse = 8 * (ops_read_slice + ops_extract_bands) + ops_mse_16

print(f"\nOps per function:")
print(f"  read_slice (1 frame): {ops_read_slice}")
print(f"  extract_bands (1 frame): {ops_extract_bands}")
print(f"  DTW (1 template, 8x8): {ops_dtw_1}, (16 templates): {ops_dtw_16}")
print(f"  MSE (1 template, 8x8): {ops_mse_1}, (16 templates): {ops_mse_16}")
print(f"  Total pipeline (8 frames + 16 templates): DTW={ops_pipeline_dtw}, MSE={ops_pipeline_mse}")
print(f"  Pipeline ops/cycle: DTW={ops_pipeline_dtw/dtw_active_cyc:.4f}, MSE={ops_pipeline_mse/mse_active_cyc:.4f}")
print(f"  Note: Difference in active cycles is {dtw_active_cyc - mse_active_cyc} cycles (~9.44 ms).")