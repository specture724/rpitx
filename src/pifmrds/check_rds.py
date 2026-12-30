import ctypes
import json
import os
from pathlib import Path
import subprocess
import tempfile
import wave


with tempfile.TemporaryDirectory(dir=".phase2") as directory:
    folder = Path(directory)
    pipe = folder / "control"
    os.mkfifo(pipe)
    control = ctypes.CDLL(".phase2/check-control.so")
    assert control.open_control_pipe(os.fsencode(pipe)) == 0
    for command, code in (("PS RPITX5", 1), ("RT Test message", 2), ("TA ON", 3)):
        assert control.poll_control_pipe() == -1
        with pipe.open("w") as writer:
            print(command, file=writer)
        assert control.poll_control_pipe() == code
    assert control.close_control_pipe() == 0
    output = folder / "mpx.wav"
    for source in ("NONE", "src/resources/SAMPLE_MONO_AUDIO.wav", "src/resources/SAMPLE_STEREO_AUDIO.wav"):
        subprocess.run(["src/pifmrds/rds_wav", source, output, "RPITX5"], check=True, timeout=20)
        with wave.open(str(output), "rb") as stream:
            assert stream.getframerate() == 228000 and stream.getnframes() == 4560000
        decoded = subprocess.check_output(["redsea", "-f", output], timeout=30)
        groups = [json.loads(line) for line in decoded.splitlines()]
        assert groups and all(g.get("pi") == "0x1234" for g in groups)
        assert any(g.get("ps", "").rstrip() == "RPITX5" for g in groups)
        assert any(g.get("radiotext") == "RPITX5" for g in groups)
        print(source, len(groups), "RDS groups, PI, PS and RT recovered")
    empty = folder / "empty.wav"
    with wave.open(str(empty), "wb") as wav:
        wav.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
    for source in (empty, folder / "missing.wav"):
        result = subprocess.run(["src/pifmrds/rds_wav", source, output, "TEST"],
                                capture_output=True, timeout=5)
        assert result.returncode == 1
