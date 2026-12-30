from pathlib import Path
import subprocess
import tempfile

import numpy as np
from check_header import compare


def receive(path, original, mode, rate, harmonic):
    phase = subprocess.check_output([
        "./dvbrf", "-S", "-i", path, "-s", "500000", "-m", mode, "-c", rate,
        "-f", str(harmonic * 20000000), "-n", str(harmonic)
    ], timeout=15)
    angles = np.frombuffer(phase, dtype=np.uint8)
    assert angles.size and angles.max() < 4
    if mode == "dvbs2" and harmonic == 1:
        compare(rate, angles)
    # 每个符号取四个样本，接收端观察到的相位随谐波次数成倍增加。
    points = np.array([1+1j, -1+1j, -1-1j, 1-1j], dtype=np.complex64)
    iq = points[(angles * harmonic) % 4].repeat(4)
    options = ["--cr", rate, "--viterbi"] if mode == "dvbs" else ["--standard", "DVB-S2"]
    recovered = subprocess.check_output([
        "leandvb", "--f32", "-f", "2000000", "--sr", "500000", *options
    ], input=iq.tobytes(), timeout=90)
    offset = recovered.find(original)
    print(mode, rate, harmonic, "packets", len(recovered) // 188,
          "payload offset", offset // 188, flush=True)
    assert len(recovered) % 188 == 0 and offset >= 0 and offset % 188 == 0


with tempfile.TemporaryDirectory(dir=".phase2") as folder:
    path = Path(folder) / "input.ts"
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-f", "lavfi", "-i",
                    "testsrc2=size=160x120:rate=25", "-t", "2", "-c:v", "mpeg2video",
                    "-f", "mpegts", path], check=True)
    original = path.read_bytes()
    print("Input packets", len(original) // 188)
    # 循环流的前后片段提供接收器建立同步所需的时间，完整比对中间一轮。
    guard = 128 * 188
    path.write_bytes(original[-guard:] + original + original[:guard])
    for mode, rate, length in (("dvbs", "carrier", 816), ("dvbs", "1/2", 13 * 1632),
                               ("dvbs2", "8/9", 8190)):
        args = ["./dvbrf", "-S", "-i", "-", "-m", mode, "-c", rate, "-f", "20000000"]
        phase = subprocess.check_output(args, input=original[:188], timeout=5)
        assert len(phase) == length
        if rate == "carrier":
            assert not any(phase)
        for bad in (original[:187], original[1:189]):
            invalid = subprocess.run(args, input=bad, capture_output=True, timeout=5)
            assert invalid.returncode == 1 and not invalid.stdout
    for mode, rates in [("dvbs", "1/2 2/3 3/4 5/6 7/8"),
                        ("dvbs2", "1/4 1/3 2/5 1/2 3/5 2/3 3/4 4/5 5/6 8/9")]:
        for rate in rates.split():
            receive(path, original, mode, rate, 1)
        receive(path, original, mode, "3/4", 7)
