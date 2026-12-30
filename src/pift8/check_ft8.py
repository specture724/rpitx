import re
import subprocess
import sys

# 传入刚编译的 pift8 路径，始终使用离线模式。
if len(sys.argv) != 2:
    sys.exit("Usage: python3 check_ft8.py PATH_TO_PIFT8")
binary = sys.argv[1]
messages = [
    "CQ CA0ALL JN06", "CQ K1ABC", " cq  k1abc fn42 ",
    "K1ABC W9XYZ", "K1ABC W9XYZ EM10", "K1ABC W9XYZ R FN42",
    "K1ABC W9XYZ +05", "K1ABC W9XYZ R+50", "K1ABC W9XYZ -12", "K1ABC W9XYZ R-09",
    "K1ABC W9XYZ -30", "K1ABC W9XYZ -31", "K1ABC W9XYZ R-50",
    "K1ABC W9XYZ RRR", "K1ABC W9XYZ RR73", "K1ABC W9XYZ 73",
    "CQ", "HELLO", "HELLO WORLD", "TEST +-. /?73", "73", "123456789ABCDEF012",
    "7FFFFFFFFFFFFFFFFF",
]


def encode(message):
    return subprocess.run([binary, "-S", "-m", message], capture_output=True, text=True)


failed = 0
for message in messages:
    # ft8code 最后一行按同步段和数据段分组。
    reference = subprocess.check_output(["ft8code", message], text=True)
    expected = "".join(reference.strip().splitlines()[-1].split())
    result = encode(message)
    actual = result.stdout.partition("FSK tones: ")[2].strip()
    if result.returncode or not re.fullmatch("[0-7]{79}", expected) or actual != expected:
        failed += 1
        print(f"{message!r}\nft8code {expected}\npift8   {actual or result.stderr}")

if failed:
    sys.exit(f"{failed} mismatches")

# 无法无损编码时必须报错，不能悄悄截断或替换字符。
invalid = [" ", "HELLO!", "HELLO WORLD 73", "800000000000000000", "K1ABC W9XYZ +51"]
for message in invalid:
    result = encode(message)
    if result.returncode <= 0 or "FSK tones:" in result.stdout:
        sys.exit(f"Expected rejection for {message!r}")
for option, value in (("-p", "nan"), ("-f", "145MHz"), ("-s", "1x"), ("-e", "2"), ("-o", "")):
    result = subprocess.run([binary, "-S", option, value], capture_output=True)
    if result.returncode != 1:
        sys.exit(f"Expected rejection for {option} {value!r}")
print(f"{len(messages)} messages matched ft8code (79 tones each), {len(invalid)} rejected, 5 invalid options rejected")
