from pathlib import Path
import subprocess
import tempfile
import numpy as np
from PIL import Image
from pysstv.color import MartinM1
from scipy.io import wavfile


def rtty(directory, space, message):
    raw = subprocess.check_output(["./pirtty", "-S", "145000000", str(space), message])
    hz = np.frombuffer(raw, dtype=np.float32)
    assert set(np.unique(hz)) == {space, space + 170}
    phase = np.cumsum(hz, dtype=np.float64) * (2 * np.pi / 100000)
    audio = directory / "rtty.wav"
    wavfile.write(audio, 100000, np.rint(24000 * np.sin(phase)).astype(np.int16))
    result = subprocess.check_output(["minimodem", "--rx", "-q", "-M", str(space + 170),
                                      "-S", str(space), "-f", audio, "rtty"], timeout=10)
    assert result == message.upper().encode(), (message, result)
    print("RTTY", space, repr(result), len(hz), "samples")


def sstv(directory):
    image = Image.open("src/resources/SAMPLE_IMAGE.jpg").convert("RGB").resize((320, 256))
    rgb = directory / "input.rgb"
    rgb.write_bytes(image.tobytes())
    output = directory / "martin.f32"
    with output.open("wb") as file:
        subprocess.run(["./pisstv", "-S", rgb, "145000000"], stdout=file, check=True, timeout=10)
    actual = np.memmap(output, dtype=np.float32, mode="r")
    reference = MartinM1(image, 100000, 16)
    reference.vox_enabled = True
    parts = [(0, 500), *reference.gen_freq_bits(), (2300, 300), (1200, 10),
             (2300, 100), (1200, 30), (0, 500)]
    hz, ms = np.array(parts).T
    # 用 0.1 微秒为单位累加时间，保留跨像素的小数采样点。
    ends = np.cumsum(np.rint(ms * 10000).astype(np.int64)) // 100
    expected = np.repeat(hz.astype(np.float32), np.diff(ends, prepend=0))
    np.testing.assert_array_equal(actual, expected)
    print("Martin M1", len(actual), "samples, 256 lines matched PySSTV")
    with rgb.open("rb") as truncated:
        truncated.seek(20)
        bad = subprocess.run(["./pisstv", "-S", "/dev/stdin", "145000000"],
                             input=truncated.read(100), capture_output=True, timeout=5)
        assert bad.returncode == 1 and b"incomplete RGB row" in bad.stderr


with tempfile.TemporaryDirectory(dir=".phase2") as tmp:
    directory = Path(tmp)
    sstv(directory)
    rtty(directory, 1000, "ABCDEFGHIJKLMNOPQRSTUVWXYZ")
    rtty(directory, 1955, "cq 1234567890 TEST 73")
    rtty(directory, 1000, "AB1CD 59/99, QTH? OK.")
    rtty(directory, 1955, "123ABC 456 7890")
    rtty(directory, 1000, "AB 73 73 CD 59 599 00")
    for n in (2, 3, 1025, 1000000):
        raw = subprocess.check_output(["./pichirp", "-S", "145000000", "100000", str(n / 200000)])
        reference = np.interp(np.arange(n), [0, n // 2, n], [-50000, 50000, -50000])
        np.testing.assert_allclose(np.frombuffer(raw, np.float32), reference, atol=0.002, rtol=0)
    raw = subprocess.check_output(["./foxhunt", "-S", "145000000", "90000"])
    np.testing.assert_array_equal(np.frombuffer(raw, np.float32), np.repeat([1100, 91100], 100000))
    print("Chirp: 4 sweep lengths matched. Foxhunt: 2 one-second tones matched.")
