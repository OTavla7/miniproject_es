Github repository:

https://github.com/OTavla7/miniproject_es.git

configuration_hanlder.c has functions to configure board: save keywords to flash and handle configuration process.

run_mode.c has functions to run the voice-activated timer: capture spoken words, match them against saved Flash templates, buffer digits/units, and control the countdown timer.

audio_dsp.c has functions to process microphone audio: handle DFSDM DMA reads, remove DC offset, run FFT/band extraction, detect speech (VAD), and compare templates (DTW/MSE).