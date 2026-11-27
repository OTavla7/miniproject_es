import numpy as np
import matplotlib.pyplot as plt

def analyze_audio(filename):
    # 1. Read and clean the data
    audio_data = []
    with open(filename, 'r') as file:
        for line in file:
            line = line.strip()
            # Try to convert the line to an integer; ignore text headers and dashes
            try:
                value = int(line)
                audio_data.append(value)
            except ValueError:
                continue

    # Convert to a numpy array
    signal = np.array(audio_data)
    
    if len(signal) == 0:
        print("No numerical data found in the file.")
        return

    # 2. Setup parameters based on your STM32 pipeline
    sample_rate = 16000 # 16 kHz from your TinyML setup
    N = len(signal)
    
    # 3. Plot the raw time-domain waveform (Amplitude)
    plt.figure(figsize=(12, 6))
    
    plt.subplot(2, 1, 1)
    time_axis = np.linspace(0, N / sample_rate, N) * 1000 # Time in milliseconds
    plt.plot(time_axis, signal, color='blue', marker='.')
    plt.title(f"Microphone Waveform ({N} samples)")
    plt.xlabel("Time (milliseconds)")
    plt.ylabel("Amplitude")
    plt.grid(True)

    # 4. Perform the FFT to find the frequencies
    # Calculate the Fast Fourier Transform
    fft_values = np.fft.rfft(signal)
    
    # Calculate the magnitude (strength) of each frequency
    fft_magnitude = np.abs(fft_values)
    
    # Generate the frequency axis for the plot
    freq_axis = np.fft.rfftfreq(N, d=1.0/sample_rate)

    # 5. Plot the frequency spectrum
    plt.subplot(2, 1, 2)
    plt.plot(freq_axis, fft_magnitude, color='red')
    plt.title("Frequency Spectrum (FFT)")
    plt.xlabel("Frequency (Hz)")
    plt.ylabel("Magnitude")
    plt.grid(True)
    
    # Highlight the dominant frequency
    dominant_freq_index = np.argmax(fft_magnitude[1:]) + 1 # Skip the 0Hz (DC) offset
    dominant_freq = freq_axis[dominant_freq_index]
    plt.axvline(x=dominant_freq, color='green', linestyle='--', label=f'Peak: {dominant_freq:.1f} Hz')
    plt.legend()

    plt.tight_layout()
    plt.show()

# Run the function on your text file
# Save your terminal output as 'audio.txt' in the same folder as this script
analyze_audio("audio.txt")