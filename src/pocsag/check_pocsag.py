from array import array
from pathlib import Path
import re
import subprocess
import sys


binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else (
    Path(__file__).resolve().parents[2] / ".phase2/pager/pocsag")


def encode(data, *options, reject=False):
    result = subprocess.run([binary, "-S", "-t", "1", *options], input=data,
                            capture_output=True, timeout=10)
    if reject:
        assert result.returncode == 1 and not result.stdout, (data[:40], options)
        return
    result.check_returncode()
    assert result.stdout and set(result.stdout) == {0, 1}
    return result.stdout


def decode(symbols, rate, mode):
    # 按累计采样时刻选取实际符号，避免非整数采样比产生漂移。
    pcm = array("h", (24000 if symbols[i * rate // 22050] else -24000
                      for i in range(len(symbols) * 22050 // rate)))
    result = subprocess.run(["multimon-ng", "-q", "-c", "-a", f"POCSAG{rate}",
                             "-b", "0", "-f", mode, "-t", "raw", "-"],
                            input=pcm.tobytes(), capture_output=True, check=True, timeout=10)
    messages = []
    for line in result.stdout.decode().splitlines():
        match = re.fullmatch(rf"POCSAG{rate}: Address: +(\d+) +Function: (\d) +"
                             rf"{mode.capitalize()}: +(.*)", line)
        assert match, line
        address, function, payload = match.groups()
        messages.append((int(address), int(function), payload.rstrip()))
    return messages


for rate in (512, 1200, 2400):
    if len(sys.argv) == 3:
        from io import BytesIO
        import numpy as np

        clock = Path(sys.argv[2]).resolve()
        exports = subprocess.check_output(["nm", "-g", clock], text=True)
        if " R rp1_internal_clock_output\n" not in exports:
            raise ValueError("Expected the internal clock test executable")
        center = 51000000 if rate == 2400 else 144999000
        bits = encode(b"123457:Hello World!\n", "-r", str(rate), "-f", str(center))
        raw = subprocess.check_output(["sudo", "-n", clock, "--pager", str(rate)],
                                      input=bits, timeout=10)
        Path(f".phase2/pager{rate}.log").write_bytes(raw)
        measured = np.loadtxt(BytesIO(raw))
        received = (measured > center).astype("u1").tobytes()
        messages = decode(received, rate, "alpha")
        errors = sum(a != b for a, b in zip(received, bits))
        print(f"FC3 {rate} baud, {len(received)} symbols, {errors} errors, {messages}", flush=True)
        assert messages == [(123457, 3, "Hello World!<NUL><NUL>")] and received == bits
        continue
    for mode, options, data, expected in (
        ("numeric", ["-n"], b"2097151:0123456789 U-[]42\r\n",
         [(2097151, 0, "0123456789 U-[]42")]),
        ("alpha", [], b"123457:Hello World!\n",
         [(123457, 3, "Hello World!<NUL><NUL>")]),
        ("alpha", [], b"15:" + b"Page" * 15, [(15, 3, "Page" * 15)]),
        ("alpha", ["-b", "1"], b"0A:Alpha\n5b:Bravo\n6C:Delta\n7d:Gamma\n8:Omega",
         [(0, 0, "Alpha"), (5, 1, "Bravo"), (6, 2, "Delta"),
          (7, 3, "Gamma"), (8, 1, "Omega")]),
    ):
        symbols = encode(data, "-r", str(rate), *options)
        actual = decode(symbols, rate, mode)
        assert actual == expected, (rate, actual, expected)
    print(f"{rate} baud OK")

# 地址位于第七帧，两个数据字和结束空闲字恰好填满一批。
data = b"6:1234567890"
symbols = encode(data, "-n", "-b", "2", "-t", "2")
assert len(symbols) == 576 + 2 * 17 * 32
assert decode(symbols, 1200, "numeric") == [(6, 2, "1234567890")] * 2
long_message = encode(data, "-n", "-b", "2", "-t", "22")
assert len(long_message) == 576 + 22 * 17 * 32
assert decode(long_message, 2400, "numeric") == [(6, 2, "1234567890")] * 22
assert encode(data, "-i") == bytes(1 - bit for bit in encode(data))
encode(b"1:" + b"x" * 65533 + b"\n")
for bad in (b"", b":x", b"-1:x", b"2097152:x", b"4294967296:x", b"1e:x",
            b"1aa:x", b"1", b"1:\n", b"1:x\x00y", b"1:\xff", b"1:ok\n2:" + b"x" * 65534):
    encode(bad, reject=True)
for option, value in (("-b", "4"), ("-b", "-1"), ("-b", "1x"), ("-r", "512x"),
                      ("-t", "0"), ("-t", "9999999999")):
    encode(data, option, value, reject=True)
encode(b"1:12x", "-n", reject=True)
for hz in ("nan", "-1", "4500", "145MHz", "inf"):
    encode(data, "-f", hz, reject=True)
print("Bounds, repeats and polarity OK")
