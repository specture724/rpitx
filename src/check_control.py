from pathlib import Path
import signal
import struct
import subprocess
import tempfile
import time

import sysv_ipc


binary = Path(".phase2/iq-control")
symbols = subprocess.check_output(["nm", binary], text=True)
for marker in ("rp1_internal_pin_count", "rp1_internal_clock_output"):
    if f" R {marker}\n" not in symbols:
        raise SystemExit("Missing internal test marker " + marker)


def pins():
    return subprocess.check_output(["pinctrl", "get", "4,6"], text=True)


def run(source, commands, stop_signal):
    memory = sysv_ipc.SharedMemory(None, sysv_ipc.IPC_CREX, size=1036, init_character=b"\0")
    try:
        args = ["sudo", "-n", "timeout", "8", binary, "-l", "-m", str(memory.key),
                "-f", "1000000", "-s", "48000", "-i", source]
        with subprocess.Popen(args, stderr=subprocess.PIPE) as proc:
            try:
                for command, data in commands:
                    memory.write(struct.pack("=if", command, data), 4)
                    memory.write(b"\1", 0)
                    deadline = time.monotonic() + 2
                    while memory.read(1) != b"\0":
                        if proc.poll() is not None:
                            raise RuntimeError(proc.stderr.read().decode())
                        if time.monotonic() >= deadline:
                            raise TimeoutError(command)
                        time.sleep(0.002)
                time.sleep(0.025)
            finally:
                if proc.poll() is None:
                    proc.send_signal(stop_signal)
                log = proc.communicate(timeout=10)[1].decode()
                print(log, end="")
            assert proc.returncode == 0, proc.returncode
            assert log.count("IQ command ") == len(commands)
            assert "pll_video" in log
        # 发送程序退出后，外部控制端仍持有原有的共享内存。
        external = sysv_ipc.SharedMemory(memory.key)
        assert external.id == memory.id
        external.detach()
    finally:
        memory.remove()
        memory.detach()


before = pins()
if before.count(" = none") != 2:
    raise SystemExit("GPIO4 or GPIO6 is in use")
with tempfile.TemporaryDirectory(dir=".phase2") as folder:
    source = Path(folder) / "usb.iq"
    with source.open("wb") as stream:
        subprocess.run(["./pissb", "-S", "src/resources/SAMPLE_MONO_AUDIO.wav"],
                       stdout=stream, check=True)
    commands = [(1111, 0), (4444, 2000000), (2222, 0), (3333, 2), (4444, 145000000),
                (4444, 443000000), (1111, 0)]
    run(source, commands + [(4444, 1000000)], signal.SIGTERM)
    assert pins() == before
    run(source, commands, signal.SIGINT)
    assert pins() == before
print("PIO/PLL mode, drive, retuning, IPC ownership and GPIO4/6 checks passed")
