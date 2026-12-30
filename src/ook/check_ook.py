import struct
import subprocess
import sys
import tempfile
from pathlib import Path


binary = Path(sys.argv[1] if len(sys.argv) > 1 else ".phase2/ookverify/sendook").resolve()


def check(args, expected=None):
    result = subprocess.run([binary, "-d", "-v", *args], capture_output=True,
                            text=True, timeout=5)
    assert "runtime error:" not in result.stderr, result
    samples = [line for line in result.stdout.splitlines() if line.startswith("sample ")]
    if expected is None:
        assert result.returncode == 1 and not samples, (args, result)
    else:
        assert result.returncode == 0, (args, result)
        assert samples == [f"sample {v} {us} us" for v, us in expected], (args, result)
        total = sum(us for _, us in expected)
        assert f"Send {len(expected)} bits, with a total duration of {total} us." in result.stderr
    return result.stdout


defaults = check([" 0 1 "], [(0, 500), (1, 500)])
assert "433920000Hz" in defaults and "3 times with a pause of 1000us" in defaults
check(["-f", "1.6G", "-r", "2147483647", "-p", "2147483647", "1"], [(1, 500)])
for flag in ("-r", "-p"):
    check([flag, "2147483648", "1"])
for flag in ("-0", "-1", "-g"):
    check([flag, "9", "01"])

# 验证单个样本和累计时长的边界。
limit = ((2**31 - 1 - 4096) // 68 - 2) * 10
check(["-1", str(limit), "1"], [(1, limit)])
check(["-1", str(limit + 1), "1"])
check(["-1", str(limit), "-0", "10", "10"])
options = ["-f", "868.3M", "-0", "10", "-1", "1.5k", "-g", "70", "-p", "0", "-r", "1"]
for mode, sequence in enumerate([
    [(1, 1500), (0, 10)],
    [(1, 1500), (0, 70), (1, 10), (0, 70)],
    [(1, 70), (0, 1500), (1, 70), (0, 10)],
]):
    assert "868300000Hz" in check(options + ["-m", str(mode), "1 0"], sequence)

for args in ([], [""], ["   "], ["01x"], ["1", "0"], ["-m", "3", "1"],
             ["-r", "0", "1"], ["-f", "0", "1"], ["-f", "1.61G", "1"],
             ["-m", "2", "-g", "9", "1"], ["-0", "300M", "00"],
             ["-1", "300M", "-m", "1", "-g", "100M", "1"]):
    check(args)
for flag in ("-0", "-1", "-g", "-f", "-r", "-m", "-p"):
    for bad in ("", "-1", "nan", "inf", "1e999", "10.5", "1k2", "4294967297", "1junk"):
        check([flag, bad, "01"])

# 使用本机对齐方式，检查相邻同状态记录和不足一微秒的余数。
record = struct.Struct("@dII")
with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / ".phase2") as directory:
    path = Path(directory) / "bits"
    args = ["-i", path]
    check(args)
    good = record.pack(0, 10000, 0) + record.pack(1, 27500, 0) + record.pack(1, 51000, 0)
    path.write_bytes(good)
    check(args, [(0, 10), (1, 27), (1, 51)])
    for data in (b"", good[:-1], good + b"x", good + record.pack(1, 9999, 0),
                 record.pack(1, 4294967295, 0) * 1001):
        path.write_bytes(data)
        check(args)
    for state in (-1, 0.5, 2, float("nan"), float("inf")):
        path.write_bytes(good + record.pack(state, 10000, 0))
        check(args)

print("sendook dry-run checks passed")
