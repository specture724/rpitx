from pathlib import Path
import sys
import numpy as np

def main():
    fn, center, rate = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
    lo = float(sys.argv[4]) if len(sys.argv) > 4 else center - rate/2
    hi = float(sys.argv[5]) if len(sys.argv) > 5 else center + rate/2
    if not np.isfinite([center, rate, lo, hi]).all() or rate <= 0 or hi < lo:
        sys.exit("invalid frequency range or sample rate")
    if Path(fn).stat().st_size % 2:
        sys.exit("incomplete I/Q sample")
    raw = np.fromfile(fn, dtype=np.uint8, count=2 * 16384 * 32)
    if raw.size < 4096:
        print("capture too short (%d samples) - is the SDR connected and "
              "is something transmitting?" % raw.size)
        return 1
    # rtl_sdr 输出交错的无符号 8 位 I/Q。每段单独消除直流分量。
    nfft = min(16384, len(raw) // 2)
    samples = raw[:len(raw) // (2*nfft) * (2*nfft)].astype(np.float64)
    iq = samples.view(np.complex128).reshape(-1, nfft)
    iq -= iq.mean(axis=1, keepdims=True)
    spec = np.fft.fftshift(np.mean(abs(np.fft.fft(iq * np.hanning(nfft)))**2, axis=0))
    freqs = np.fft.fftshift(np.fft.fftfreq(nfft, 1.0/rate)) + center
    mask = (freqs >= lo) & (freqs <= hi)
    if not mask.any():
        print("no frequency in range"); return 1
    i = np.argmax(np.where(mask, spec, -np.inf))
    floor = np.median(spec[mask])
    if floor <= 0:
        sys.exit("no measurable noise floor")
    pk = freqs[i]
    if 0 < i < nfft-1 and 0 < spec[i-1] < spec[i] > spec[i+1] > 0:
        d = 0.5 * (np.log(spec[i-1]) - np.log(spec[i+1])) / \
            (np.log(spec[i-1]) - 2*np.log(spec[i]) + np.log(spec[i+1]))
        pk += d * rate/nfft
    print("peak: %.1f Hz  (bin %.1f Hz, peak/median %.1f dB, clipping %.4f%%)" %
          (pk, rate/nfft, 10*np.log10(spec[i] / floor),
           100*np.mean((raw == 0) | (raw == 255))))
    return 0

if __name__ == "__main__":
    sys.exit(main())
