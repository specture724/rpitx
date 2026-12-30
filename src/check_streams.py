from pathlib import Path
import os
import subprocess
import sys
import time

if not os.access("/proc/device-tree/axi/pcie@1000120000/rp1", os.R_OK):
    sys.exit("RP1 required")
directory = Path("../.phase2")
dvb = directory / "dvb-int"
iq = directory / "iq-int"
rf = directory / "rpitx-int"
ts = directory / "pio.ts"
for program in (dvb, iq, rf):
    symbols = subprocess.check_output(["nm", program], text=True)
    if " R rp1_internal_pin_count\n" not in symbols:
        sys.exit(f"Missing internal PIO build marker in {program}")


def check(args, minimum, maximum):
    start = time.monotonic()
    subprocess.run(args, check=True, timeout=maximum + 2)
    duration = time.monotonic() - start
    print(*args, f"{duration:.4f} s", flush=True)
    if not minimum <= duration <= maximum:
        sys.exit("Unexpected transfer duration")


subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i",
                "testsrc2=size=160x120:rate=25", "-t", "0.4", "-c:v", "mpeg2video",
                "-f", "mpegts", ts], check=True)
for mode, rates in [("dvbs", "1/2 2/3 3/4 5/6 7/8"),
                    ("dvbs2", "1/4 1/3 2/5 1/2 3/5 2/3 3/4 4/5 5/6 8/9")]:
    for rate in rates.split():
        numerator, denominator = map(int, rate.split("/"))
        seconds = ts.stat().st_size * 4 * denominator / numerator / 500000
        check([dvb, "-i", ts, "-m", mode, "-f", "145000000", "-s", "500000",
               "-c", rate], seconds * 0.93, seconds * 1.6 + 0.08)

audio = directory / "streams.wav"
subprocess.run(["sox", "resources/SAMPLE_STEREO_AUDIO.wav", audio, "trim", "0", "0.5"], check=True)
for script, mode, stride in (("testam.sh", "RFA", 16), ("testnfm.sh", "RF", 16),
                             ("testssb.sh", "IQFLOAT", 8)):
    samples = directory / (mode + ".samples")
    with samples.open("wb") as out:
        subprocess.run(["./" + script, "-S", ".phase2/streams.wav"], cwd="..",
                       stdout=out, check=True, timeout=10)
    assert samples.stat().st_size == 24000 * stride
    check([rf, "-m", mode, "-i", samples, "-f", "1000000", "-s", "48000"], 0.495, 0.6)

# 输入为 RTL-SDR 的 2.048 MS/s 交错无符号八位 IQ，两个通道同时进行抗混叠抽取。
for name in sys.argv[1:]:
    samples = directory / "windows.f32"
    subprocess.run(["sox", "-D", "-r", "2048000", "-c", "2", "-t", "u8", name,
                    "-r", "128000", "-t", "f32", samples], check=True)
    seconds = samples.stat().st_size / (8 * 128000)
    check([iq, "-t", "float", "-i", samples, "-f", "1000000", "-s", "128000"],
          seconds * 0.99, seconds * 1.05 + 0.08)
    check([iq, "-t", "u8", "-i", name, "-f", "1000000", "-s", "2048000"],
          seconds * 0.99, seconds * 1.05 + 0.08)
