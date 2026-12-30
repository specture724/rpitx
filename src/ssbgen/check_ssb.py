from pathlib import Path
import subprocess
import tempfile

import numpy as np
from scipy.io import wavfile


Path(".phase2").mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=".phase2") as directory:
    folder = Path(directory)
    audio = folder / "input.wav"
    output = folder / "iq.wav"
    t = np.arange(49001) / 48000
    tones = np.array([500, 1000, 2200])
    mono = np.mean(np.cos(2*np.pi*tones[:, None]*t), axis=0).astype(np.float32)
    for signal in (mono, np.column_stack((mono, mono * 0.5))):
        wavfile.write(audio, 48000, signal)
        for options, sign in (([], 1), (["-L"], -1)):
            raw = subprocess.check_output(["./pissb", "-S", *options, audio], timeout=10)
            samples = np.frombuffer(raw, dtype=np.complex64)
            assert samples.size == t.size and np.isfinite(samples).all()
            subprocess.run(["./pissb", *options, audio, output], check=True, timeout=10)
            rate, iq = wavfile.read(output)
            assert rate == 48000 and np.array_equal(iq.view(np.complex64).ravel(), samples)
            spectrum = np.abs(np.fft.fft(samples[-48000:]))
            wanted = spectrum[sign * tones]
            suppression = 20 * np.log10(wanted / spectrum[-sign * tones])
            print(signal.shape, sign, "image suppression dB", suppression.round(2))
            assert wanted.min() > 100 and suppression.min() > 40
            if signal.ndim == 2:
                np.testing.assert_allclose(samples, reference[sign] * 0.75, atol=1e-5)
            else:
                if sign == 1:
                    reference = {}
                reference[sign] = samples
    for rate, frames in ((44100, mono), (48000, mono[:0]), (48000, np.tile(mono[:, None], (1, 3)))):
        wavfile.write(audio, rate, frames)
        assert subprocess.run(["./pissb", "-S", audio], capture_output=True).returncode == 1
    wavfile.write(audio, 48000, mono)
    before = audio.read_bytes()
    assert subprocess.run(["./pissb", audio, audio]).returncode == 1
    assert audio.read_bytes() == before
