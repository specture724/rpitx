import json
import math
from pathlib import Path
import signal
import subprocess
import sys

import numpy as np


binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else (
    Path(__file__).resolve().parents[2] / ".phase2/cwcheck/morse")


def encode(message, wpm, freq="433000000", reject=False):
    result = subprocess.run([binary, "-S", freq, str(wpm), message],
                            capture_output=True, timeout=5)
    if reject:
        assert result.returncode == 1 and not result.stdout, result
        return
    result.check_returncode()
    timing = json.loads(result.stderr)
    units = result.stdout
    assert set(units) == {0, 1}
    rate = timing["rate"]
    assert math.isclose(1 / rate, 1.2 / wpm, rel_tol=2e-7)
    # Pi 4 先用单精度相乘，再截断为整数 Hz。Pi 5 用双精度计算周期。
    up = timing["upsample"]
    pcm = int(np.float32(rate) * np.float32(up))
    assert 1000 <= pcm <= 1000000
    assert math.isclose(up / pcm, 1.2 / wpm, rel_tol=2e-7), (timing, pcm)
    assert 4 <= timing["capacity"] <= 24
    return units, rate


def decode(units, rate, wpm):
    # 用实际符号调制 800 Hz 音频，按累计时间取整，避免逐点舍入误差。
    edges = np.rint(np.arange(len(units) + 1) * 22050 / rate).astype(int)
    envelope = np.repeat(np.frombuffer(units, dtype=np.uint8), np.diff(edges))
    tone = np.sin(2 * np.pi * 800 * np.arange(len(envelope)) / 22050)
    pcm = (20000 * tone * envelope).astype(np.int16)
    dit = str(round(1200 / wpm))
    result = subprocess.run(["multimon-ng", "-q", "-c", "-a", "MORSE_CW",
                             "-y", "-d", dit, "-g", dit, "-t", "raw", "-"],
                            input=pcm.tobytes(), capture_output=True, check=True, timeout=10)
    return result.stdout.decode().strip()


paris = bytes(map(int, "10111011101" "000" "10111" "000" "1011101" "000"
                       "101" "000" "10101" "0000000"))
for speed in (1, 1.001, 5, 12.5, 20, 23.125, 60, 1000):
    units, rate = encode("paris", speed)
    assert units == paris and len(units) == 50
    assert math.isclose(len(units) / rate, 60 / speed, rel_tol=2e-7)
    assert encode("  PARIS   Paris ", speed)[0] == paris * 2

for speed, message in ((20, "PARIS PARIS"), (15, "CQ TEST 0123456789"),
                       (24, "ABCDEFGHIJKLMNOPQRSTUVWXYZ")):
    actual = decode(*encode(message, speed), speed)
    assert actual == message, (message, actual)
    print(speed, "WPM", actual)

for message in ("", "   ", "A?", "é"):
    encode(message, 20, reject=True)
for bad in ("nan", "inf", "0", "-1", "20x", "1e100"):
    encode("E", bad, reject=True)
    encode("E", 20, bad, reject=True)

# 等输出管道填满后发信号，确保只执行离线路径。
for sig in (signal.SIGINT, signal.SIGTERM):
    with subprocess.Popen([binary, "-S", "1000000", "20", "0" * 100000],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
        assert proc.stdout.read(1) == b"\x01"
        proc.send_signal(sig)
        proc.communicate(timeout=5)
        assert proc.returncode == 128 + sig
print("Timing, validation and signals OK")
