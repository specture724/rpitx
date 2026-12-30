import argparse
from array import array
from pathlib import Path
import struct
import subprocess
import tempfile


fixtures = Path(__file__).resolve().parents[2] / ".phase2"


def check(binary, mode, source, expected, *options):
    pipe = isinstance(source, bytes)
    command = [binary, "-S", "-m", mode, "-i", "-" if pipe else source, *options]
    result = subprocess.run(command, input=source if pipe else None,
                            capture_output=True, timeout=5)
    if expected is None:
        if result.returncode > 0:
            return
    elif result.returncode == 0 and result.stdout == expected:
        return
    raise AssertionError(
        f"{command}, input={len(source) if pipe else source}, "
        f"exit={result.returncode}, output={len(result.stdout)}, stderr={result.stderr!r}"
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=Path)
    binary = parser.parse_args().binary.resolve()
    scratch = fixtures / "v1stream"
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as directory:
        directory = Path(directory)
        source = directory / "source.wav"
        subprocess.run(["sox", "resources/SAMPLE_STEREO_AUDIO.wav", "-r", "48000",
                        source, "trim", "0", "0.5"], check=True)
        for mode, tool in (("RF", "pifm"), ("RFA", "piam")):
            subprocess.run([binary.parent / tool, source, directory / f"{mode}.samples"], check=True)
        with (directory / "IQFLOAT.samples").open("wb") as stream:
            subprocess.run([binary.parent / "pissb", "-S", source], stdout=stream, check=True)
        # 从实际浮点采样生成对应的有符号整数输入。
        iq = array("f", (directory / "IQFLOAT.samples").read_bytes())
        integers = array("h", (max(-32768, min(32767, round(x * 32768))) for x in iq))
        iq_path = Path(directory) / "IQ.samples"
        iq_path.write_bytes(integers.tobytes())
        damaged = Path(directory) / "damaged.samples"
        for mode, stride in (("IQ", 4), ("IQFLOAT", 8), ("RF", 16), ("RFA", 16)):
            path = iq_path if mode == "IQ" else directory / f"{mode}.samples"
            data = path.read_bytes()
            if len(data) < 4001 * stride:
                raise ValueError(f"Insufficient samples in {path}")
            if mode == "IQ":
                expected = array("f", (x / 32768 for x in integers)).tobytes()
            elif mode == "IQFLOAT":
                expected = data
            else:
                # 每条记录后面的八个字节不参与转换。
                expected = array("f", array("d", data)[::2]).tobytes()
            width = 8 if mode.startswith("IQ") else 4
            check(binary, mode, path, expected)
            check(binary, mode, data, expected)
            for count in (1, 3999, 4000, 4001):
                check(binary, mode, data[:count * stride], expected[:count * width])
            check(binary, mode, b"", None)
            check(binary, mode, Path(directory), None)
            for size in (1, 2 * stride - 1, 4000 * stride + 1, 4000 * stride + stride // 2):
                damaged.write_bytes(data[:size])
                check(binary, mode, damaged, None)
                check(binary, mode, data[:size], None)
            if mode != "IQ":
                values = [float("nan"), float("inf"), -float("inf")]
                if mode != "IQFLOAT":
                    values.append(1e100)
                for value in values:
                    for offset in ((0, 4) if mode == "IQFLOAT" else (0,)):
                        bad = bytearray(data[:2 * stride])
                        struct.pack_into("f" if mode == "IQFLOAT" else "d", bad, stride + offset, value)
                        damaged.write_bytes(bad)
                        check(binary, mode, damaged, None)
                        check(binary, mode, bytes(bad), None)

        sample = iq_path.read_bytes()[:4]
        check(binary, "IQ", sample, array("f", (x / 32768 for x in integers[:2])).tobytes(),
              "-f", "1.6e9", "-p", "-0.25", "-s", "48000", "-q", "3")
        check(binary, "VFO", sample, None)
        check(binary, "IQ", iq_path, None, "-l")
        for option in ("-f", "-p", "-s", "-q"):
            for invalid in ("", "1x", "nan", "inf", "1e999", "1e-999"):
                check(binary, "IQ", sample, None, option, invalid)
        for option in ("-s", "-q", "-f"):
            for invalid in ("0", "-1", "2147483648", "9" * 40):
                check(binary, "IQ", sample, None, option, invalid)
    print("IQ, IQFLOAT, RF and RFA sample checks passed")


if __name__ == "__main__":
    main()
