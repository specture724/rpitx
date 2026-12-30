import argparse
import json
from pathlib import Path
import subprocess


def run(binary, *args, reject=False):
    result = subprocess.run([binary, "-S", *args], capture_output=True, timeout=5)
    if result.returncode != int(reject) or b"runtime error:" in result.stderr:
        raise AssertionError((binary, args, result.returncode, result.stderr))
    if reject:
        assert not result.stdout, args
        return
    frame = json.loads(result.stdout)
    assert all(type(s) is int for s in frame["symbols"])
    return frame


def costas(row):
    # 固定水平距离后，所有纵向位移必须互不相同。
    return all(len({b - a for a, b in zip(row, row[d:])}) == 8 - d
               for d in range(1, 8))


def check_corel(binary):
    # 表只收录部分排列，命令行无法携带第零行对应的空字节。
    sync = (0, 2, 5, 6, 4, 1, 7, 3)

    def check(message, frequency="14.07e6"):
        frame = run(binary, frequency, message)
        symbols = frame["symbols"]
        assert frame["symbol_rate"] == 4 and frame["spacing_hz"] == 4
        assert frame["upsample"] == 100
        assert len(symbols) / frame["symbol_rate"] == 2 * (len(message) + 1)
        assert tuple(symbols[:8]) == sync
        return tuple(symbols[8:])

    rows = {}
    for index in range(1, 184):
        row = check(bytes([index]))
        assert sorted(row) == list(range(8)) and costas(row), (index, row)
        rows[index] = row
    assert rows[1] == sync and rows[183] == (7, 5, 2, 6, 1, 0, 3, 4)
    assert sorted(set(rows.values())) == list(rows.values())
    # 用单字节结果核对多字节帧的顺序、重复和边界。
    for message, hz in [(bytes(range(183, 163, -1)), "1"), (b"F5OEO" * 4, "1600000000")]:
        assert check(message, hz) == tuple(tone for byte in message for tone in rows[byte])
    for message in (b"", b"A"*21, b"A\xb8", b"\xff"):
        run(binary, "1000000", message, reject=True)
    run(binary, "1", reject=True)
    run(binary, "1", "A", "extra", reject=True)
    print("Corel8: 183 distinct Costas rows, sync, frames and timing OK")


# 来自 opera/decode_opera.cpp 的三个 call_* 数组，末尾补一个零位。
EXAMPLES = {
    "AA1AA": "b4b2cd32acb34acccd32ab354cd4b4ad34d4cab32ad4ad554ad3352cd4ca",
    "7L1RLL": "ad2d2acaaab4b2ab352aab5332ccd2ab32cb4cd553532ccd4d4b4cb4aaac",
    "F5OEO": "b52d554d4cccad52ad34ab552ad332cd2d54b4b35354aad4d52b2d3534ca",
}


def check_opera(binary):
    for call, reference in EXAMPLES.items():
        expected = [int(bit) for bit in f"{int(reference, 16):0240b}"[:-1]]
        for mode in (0.5, 1, 2, 4, 8, 16, 32):
            frame = run(binary, call, str(mode), "14.07e6")
            bits = frame["symbols"]
            assert len(bits) == 239 and bits[0] == 1
            assert all(pair in ((0, 1), (1, 0)) for pair in zip(bits[1::2], bits[2::2]))
            assert bits == expected, (call, mode)
            assert frame["sample_rate"] == 12500
            samples = len(bits) * frame["samples_per_symbol"]
            assert samples * 1000 == 239 * 256 * mode * frame["sample_rate"]
        assert run(binary, call.lower(), ".5", "1")["symbols"] == expected
    run(binary, "K1A", "1.0", "1600000000")
    for call in ("", "A", "A1", "AA1", "ABCDE", "A1ABCD", "AA1ABCD",
                 "AA1A2", "A!1AB", "A1 A", b"A1\xff"):
        run(binary, call, "1", "1", reject=True)
    for mode in ("", "0", ".25", "1.5", "3", "64", "nan", "inf", "1x", "1e999"):
        run(binary, "AA1AA", mode, "1", reject=True)
    run(binary, "AA1AA", "1", reject=True)
    run(binary, "AA1AA", "1", "1", "extra", reject=True)
    print("Opera: 3 reference frames, Manchester pairs and 7 mode timings OK")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("corel8", type=Path)
    parser.add_argument("piopera", type=Path)
    args = parser.parse_args()
    corel, opera = args.corel8.resolve(), args.piopera.resolve()
    check_corel(corel)
    check_opera(opera)
    for hz in ("", "0", "-1", "1600000001", "inf", "nan", "1e999", "1Hz", " 1", "0x10"):
        run(corel, hz, "A", reject=True)
        run(opera, "F5OEO", "1", hz, reject=True)
    print("Invalid arguments rejected")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Run without -O to enable assertions")
    main()
