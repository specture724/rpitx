import argparse
from pathlib import Path
import subprocess
import time

import numpy as np


rate = 2048000
size = 8192
step = rate // size


def capture(args, base):
    command = ("cd ~/repos/rpitx && export TMPDIR=$PWD/.phase2 && "
               "nm .phase2/check-clock | grep -q ' R rp1_internal_clock_output$' && "
               f"sudo -n .phase2/check-clock --observe {args.clock}")
    with subprocess.Popen(["ssh", args.host, command], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE) as pi:
        if pi.stdout.readline().strip() != b"# ready":
            raise RuntimeError("Internal clock test unavailable")
        with base.with_suffix(".log").open("wb") as log:
            rx = subprocess.Popen([args.receiver, "-f", str(args.center), "-g", str(args.gain),
                                   "-s", str(rate), "-n", "9436672", base.with_suffix(".iq")],
                                  stderr=log, stdin=subprocess.DEVNULL)
            try:
                time.sleep(1)
                if rx.poll() is not None:
                    raise RuntimeError("Receiver exited before sampling")
                data = pi.communicate(b"1\n", timeout=8)[0]
                if pi.returncode or b"GPIO4/6 restored" not in data:
                    raise RuntimeError("Clock verification failed")
                base.with_suffix(".txt").write_bytes(data)
                if rx.wait(timeout=8):
                    raise RuntimeError("Receiver failed")
            finally:
                if rx.poll() is None:
                    rx.terminate()
                    rx.wait(timeout=5)


def analyse(args, base):
    raw = np.fromfile(base.with_suffix(".iq"), dtype=np.uint8)
    if raw.size < 2 * rate * 3:
        raise ValueError("Incomplete IQ capture")
    table = np.loadtxt(base.with_suffix(".txt"))
    assert table.shape == (32, 3)
    freq = table[:, args.column]
    levels, order = np.unique(np.rint(freq).astype(int), return_inverse=True)
    assert len(levels) == 4
    offsets = np.arange(-100000, 100001, step)
    bins = np.rint((levels[:, None] - args.center + offsets) / step).astype(int)
    assert np.max(np.abs(bins)) < size // 2
    frames = raw[:raw.size // (2*size) * (2*size)].reshape(-1, size, 2)
    power = []
    for start in range(0, len(frames), 48):
        data = frames[start:start+48].astype(np.float32) - 127.5
        iq = data[..., 0] + 1j*data[..., 1]
        fft = np.fft.fft(iq * np.hanning(size), axis=1)
        power.append(10*np.log10(1e-12 + abs(fft[:, bins])**2))
    db = np.concatenate(power)
    db -= np.median(db, axis=0)
    # 只用前 16 个时隙寻找起点与频偏，后 16 个独立判断。
    cumulative = np.cumsum(db, axis=0)
    avgs = (cumulative[16:] - cumulative[:-16]) / 16
    length = len(avgs) - 31*20
    scores = sum(avgs[i*20:i*20+length, tone] for i, tone in enumerate(order[:16]))
    first, correction = np.unravel_index(np.argmax(scores), scores.shape)
    held = avgs[first+np.arange(16, 32)*20, :, correction]
    matches = np.count_nonzero(held.argmax(axis=1) == order[16:])
    selected = held[np.arange(16), order[16:]]
    delta = float(np.mean((4*selected - held.sum(axis=1))/3))
    print(base, "samples", raw.size//2, "clip fraction", np.mean((raw == 0) | (raw == 255)))
    print("start ms", (first+1)*4, "candidate offset Hz", offsets[correction],
          "held out matches", matches, "/16, contrast dB", round(delta, 3))
    print("Detected" if matches >= 14 and delta >= 3 else "No confirmed clock detection")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("base", type=Path)
    parser.add_argument("--center", type=int, required=True)
    parser.add_argument("--column", type=int, choices=[1, 2], default=1)
    parser.add_argument("--clock", type=int, choices=[145, 443], default=443)
    parser.add_argument("--gain", type=float, default=32.8)
    parser.add_argument("--host", default="dragon")
    parser.add_argument("--receiver")
    args = parser.parse_args()
    if args.receiver:
        capture(args, args.base)
    analyse(args, args.base)
