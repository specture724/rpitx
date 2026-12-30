from pathlib import Path
import subprocess
import sys

import numpy as np


def convert(data, fmt, *args, reject=False):
    binary = ["./sendiq", "-S", "-t", fmt, "-i", "-", *args]
    proc = subprocess.run(binary, input=data, capture_output=True, timeout=10)
    if proc.returncode != int(reject):
        raise AssertionError((binary, proc.returncode, proc.stderr))
    return np.frombuffer(proc.stdout, dtype=np.complex64)


source = subprocess.check_output(["./pissb", "-S", "src/resources/SAMPLE_MONO_AUDIO.wav"])
audio = np.frombuffer(source, dtype=np.float32)[:24002]
for fmt, data, expected in [
        ("float", audio, audio),
        ("double", audio.astype(np.float64), audio),
        ("u8", (audio*127+128).astype("u1"), (np.trunc(audio*127+128)-127.5)/128),
        ("i16", (audio*32768).astype("i2"), np.trunc(audio*32768)/32768)]:
    for count in (1, 3999, 4000, 4001, 12001):
        raw = data[:2*count].tobytes()
        iq = convert(raw, fmt)
        np.testing.assert_array_equal(iq.view(np.float32), expected[:2*count])
        convert(raw[:-1], fmt, reject=True)
    dds = convert(data.tobytes(), fmt, "-d", "-p", "3.5")
    assert np.all(dds == 10+3.5j)
    print(fmt, "conversion, DDS, partial pairs and burst boundaries passed")

for name, value in (("-m", "abc"), ("-m", "0"), ("-p", "nan"), ("-p", "7.1"),
                    ("-h", "0"), ("-s", "3200001"), ("-f", "inf")):
    convert(source[:8], "float", name, value, reject=True)
for bad in (np.nan, np.inf, -np.inf, 1e100):
    convert(np.array([bad, 0.0]).tobytes(), "double", reject=True)
convert(b"", "float", reject=True)
for count in (4000, 4001, 8000, 8001, 12000):
    assert len(convert(source[:count*8], "float", "-s", "400000")) == count // 2

# 带外音调直接抽取时会混叠至负频率，验证滤波器同时保持复数相位方向。
t = np.arange(400000) / 400000
tones = (np.exp(2j*np.pi*20000*t) + np.exp(2j*np.pi*160000*t)).astype(np.complex64)
out = convert(tones.tobytes(), "float", "-s", "400000")
assert len(out) == 200000
spectrum = np.abs(np.fft.fft(out[5000:-5000])) / 190000
suppression = 20*np.log10(spectrum[19000]/spectrum[-38000])
assert abs(spectrum[19000]-1) < 0.005 and suppression > 70
print("200 kS/s, alias rejection dB", round(suppression, 2))

for name in sys.argv[1:]:
    raw = Path(name).read_bytes()
    rate = 186182
    iq = convert(raw, "u8", "-s", "2048000")
    reference = subprocess.check_output(["sox", "-D", "-r", "2048000", "-c", "2",
                                         "-t", "u8", "-", "-r", str(rate), "-t", "f32", "-"],
                                        input=raw, timeout=30)
    ref = np.frombuffer(reference, dtype=np.complex64)
    assert abs(len(iq) - len(ref)) <= 1
    end = min(len(iq), len(ref)) - 1024
    band = np.abs(np.fft.fftfreq(end - 1024, 1/rate)) < 50000
    def baseband(samples):
        data = samples[1024:end]
        return np.fft.fft((data - np.mean(data))*np.hanning(len(data)))[band]
    a, b = baseband(iq), baseband(ref)
    correlation = np.vdot(a, b).real / (np.linalg.norm(a)*np.linalg.norm(b))
    print(name, len(iq), "frames, SoX correlation within ±50 kHz", round(correlation, 7))
    assert correlation > 0.999
