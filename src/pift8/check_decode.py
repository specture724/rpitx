from pathlib import Path
import subprocess
import numpy as np
from scipy.io import wavfile

directory = Path(".phase2/ft8-decode")
directory.mkdir(exist_ok=True)
table = np.loadtxt(".phase2/clock.log")
rate = 12000
for carrier in (145000000, 443000000):
    targets = carrier + 1240 + np.arange(8) * 6.25
    frequencies = table[np.isin(table[:, 0], targets), 1] - carrier
    np.testing.assert_allclose(frequencies, targets - carrier, atol=1.5, rtol=0)
    for message in ("CQ K1ABC FN42", "K1ABC W9XYZ R-09", "HELLO WORLD"):
        output = subprocess.check_output(["./pift8", "-S", "-m", message], text=True)
        symbols = np.array(list(output.partition("FSK tones: ")[2].strip()), dtype=int)
        if symbols.shape != (79,) or symbols.max() > 7:
            raise ValueError("Invalid FT8 symbols")
        # 根据真实分频寄存器计算音频频率。时间轴使用标称的 160 毫秒符号周期。
        phase = np.cumsum(np.repeat(frequencies[symbols], 1920)) * (2 * np.pi / rate)
        audio = np.zeros(15 * rate, dtype=np.int16)
        audio[6000:6000 + len(phase)] = np.rint(16000 * np.sin(phase))
        name = "261229_120000.wav"
        wavfile.write(directory / name, rate, audio)
        decoded = subprocess.check_output(["jt9", "-8", "-p", "15", "-a", ".", "-t", ".", name],
                                          cwd=directory, text=True, timeout=15)
        if message not in decoded:
            raise ValueError(f"{message}: {decoded}")
        print(carrier, decoded.strip())
