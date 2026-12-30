import string
import subprocess


def encode(call, message):
    return subprocess.run(["./pifsq", "-S", "-c", call, message, "145000000"],
                          capture_output=True, timeout=5)


messages = [string.printable[:95][i:i+19] for i in range(0, 95, 19)]
messages += ["Test", "test 73", "Abc\n123", " "]
for call in ("F5OEO", "K1ABC", "W9XYZ/P"):
    for message in messages:
        expected = subprocess.check_output([".phase2/fsq-ref", call, message])
        actual = encode(call, message)
        actual.check_returncode()
        assert actual.stdout == expected, (call, message)
for call, message in [("", "test"), ("K1ABC", "\t"), ("K1ABC", "x"*40), ("1:X", "test")]:
    result = encode(call, message)
    assert result.returncode == 1 and not result.stdout
print("FSQ: 27 messages matched fldigi varicode and CRC8, 4 rejected")
