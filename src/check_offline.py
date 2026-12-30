import math
from datetime import datetime
from zoneinfo import ZoneInfo
import time
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

os.chdir(Path(__file__).resolve().parents[1])
scratch = Path(".phase2").resolve()
scratch.mkdir(exist_ok=True)
os.environ["TMPDIR"] = str(scratch)


def run(*args):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE).stdout


def reject(*args):
    result = subprocess.run(args, capture_output=True, timeout=5)
    assert result.returncode in (1, 2), (args, result.returncode, result.stderr)


record = struct.Struct("<dII")
data = run("sh", "pi5_sdr_test.sh", "samples", "100000", "1000", "1000", "5")
assert len(data) == 40000 * record.size
for i, (value, wait, pad) in enumerate(record.iter_unpack(data)):
    assert abs(value - 1000 * math.sin(math.pi * i / 4)) < 1e-7
    assert (wait, pad) == (1, 0)
print("PASS samplerf: 40000 records")

with tempfile.TemporaryDirectory(dir=scratch) as folder:
    source = Path(folder) / "stereo.wav"
    out = Path(folder) / "samples.ft"
    start = int(time.time()) // 60
    run("./pidcf77", out)
    end = int(time.time()) // 60
    full = record.pack(1.0, 20833, 0) * 4800
    reduced = record.pack(0.15, 20833, 0) * 4800
    bits = []
    with out.open("rb") as stream:
        for second in range(59):
            data = stream.read(len(full) * 10)
            assert data in (reduced + full * 9, reduced * 2 + full * 8)
            bits.append(int(data.startswith(reduced * 2)))
        assert stream.read() == full * 10
    for lo, hi in ((21, 29), (29, 36), (36, 59)):
        assert sum(bits[lo:hi]) % 2 == 0
    def field(lo, hi):
        return sum(b * w for b, w in zip(bits[lo:hi], (1, 2, 4, 8, 10, 20, 40, 80)))
    values = [field(lo, hi) for lo, hi in ((21, 28), (29, 35), (36, 42), (42, 45), (45, 50), (50, 58))]
    times = [datetime.fromtimestamp((minute + 1) * 60, ZoneInfo("Europe/Berlin")) for minute in (start, end)]
    assert bits[20] and any(values == [t.minute, t.hour, t.day, t.isoweekday(), t.month, t.year % 100]
                            and bits[17:19] == [bool(t.dst()), not t.dst()] for t in times)
    print("PASS DCF77: 60 seconds, 2880000 samples, date, time and parity")
    for channels in ("STEREO", "MONO"):
        run("sox", f"src/resources/SAMPLE_{channels}_AUDIO.wav", "-b", "16",
            source, "trim", "0", "0.205", "rate", "48000")
        with wave.open(str(source), "rb") as wav:
            n = wav.getnchannels()
            length = wav.getnframes()
            pcm = list(struct.iter_unpack("<" + "h" * n, wav.readframes(length)))
        for tool, scale, offset in ((["./piam"], 1, 0), (["./pifm"], 12000, 0),
                                    (["./piam", "-e"], 0.5, 0.5), (["./pifm", "-n"], 7000, 0)):
            run(*tool, source, out)
            raw = out.read_bytes()
            assert len(raw) == length * record.size
            for frame, (x, wait, pad) in zip(pcm, record.iter_unpack(raw)):
                assert x == sum(frame) * scale / (n * 32768) + offset
                assert (wait, pad) == (20833, 0)
            reject(*tool, source, source)
        print("PASS", channels, length, "frames, AM and FM")
    reject("./rpitx", "-m", "RF", "-i", source, "-s", "0")
    reject("./rpitx", "-m", "IQFLOAT", "-l", "-i", "-")
    reject("./rpitx", "-m", "invalid")
    reject("./rpitx", "-f", "nan", "-m", "RF", "-i", source)
    reject("./sendiq", "-i", source, "-t", "invalid")
    reject("./sendiq", "-i", source, "-h", "0")
    reject("./pichirp", "1000000", "2000")
    reject("./pifsq", "x"*80, "1000000")
    reject("./pirtty", "1000000", "1955", "~")
    reject("./pisstv", source, "1000000")
    reject("./corel8", "1000000", "x" * 21)
    reject("./morse", "1000000", "10", "~")
    reject("./foxhunt", "1000000")
    reject("./dvbrf", "-i", source, "-c", "1/2", "-n", "2")
    reject("./dvbrf", "-i", source, "-c", "1/2", "-m", "invalid")
    reject("./dvbrf", "-i", source, "-c", "1/2", "-s", "0")
    reject("./piopera", "ABCDEFG", "1", "1000000")
    reject("./freedv", Path(folder) / "missing", "1000000")
    reject("./pifmrds", "-freq", "nan")
    reject("./pifmrds", "-pi", "10000")
    reject("./pifmrds", "-ppm", "inf")
    reject("./pifmrds", "-audio", Path(folder) / "missing.wav")
    reject("./pifmrds", "-ctl", Path(folder) / "missing.ctl")
    reject("sh", "pi5_sdr_test.sh", "samples", "20000001")
    reject("sh", "pi5_sdr_test.sh", "samples", "0")
    print("PASS invalid arguments and input files")
