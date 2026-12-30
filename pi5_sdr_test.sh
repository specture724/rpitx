#!/bin/sh
# Raspberry Pi 5 PIO FM transmitter -> external SDR verification.
#
# The Pi transmits on GPIO4 (the RP1 PIO output); the SDR lives on a
# separate computer. Run the tx mode here, tune the SDR over there.
#
# usage (on the Pi):
#   ./pi5_sdr_test.sh tx [carrier] [deviation] [tone] [duration]
#     carrier   base carrier Hz, default 10000000 (10 MHz).
#              The PIO square wave has strong ODD harmonics, so a 10 MHz
#              carrier is receivable at 50/70/90 MHz... (RTL-SDR range).
#              The script prints the *actual* carrier and harmonic: the PIO
#              waveform program runs 2P+8 PIO cycles per period, not
#              2(P+3), so the emitted carrier differs from the request.
#     deviation FM deviation Hz, default 0 (unmodulated carrier, best
#              for a frequency-accuracy check on the SDR spectrum).
#     tone      audio tone Hz (used when deviation != 0), default 1000.
#     duration  seconds, default 5.
#   ./pi5_sdr_test.sh selfcheck [carrier] [duration]
#     No SDR needed: transmit and count GPIO4 transitions through
#     /dev/gpiomem0 while running.  trans>0 means the Pi is emitting
#     (separates Pi-side faults from SDR-side ones).
#   ./pi5_sdr_test.sh rx [carrier]
#     Optional: if an SDR happens to be attached to the Pi itself, do
#     the harmonic IQ capture + FFT peak check locally.
#
# samples 模式仅向标准输出写入 samplerf 数据。
set -eu
MODE=${1:-}
case "$MODE" in
	tx|rx|selfcheck|samples) ;;
	*) echo "usage: $0 tx|rx|selfcheck|samples [carrier] [deviation] [tone] [duration]" >&2; exit 2 ;;
esac
CARRIER=${2:-10000000}
DEV=${3:-0}
TONE=${4:-1000}
DUR=${5:-5}
RATE=8000
if [ "$MODE" = "selfcheck" ]; then
	DUR=${3:-5}
	DEV=0
fi

# actual carrier the PIO backend emits for the requested frequency:
#   P = round(200e6 / (2*f) - 4),  actual = 200e6 / (2*P + 8)
ACTUAL=$(python3 - "$CARRIER" <<'EOF'
import math, sys
f = int(sys.argv[1])
if not 1 <= f <= 20000000:
    sys.exit("PIO carrier must be in 1..20000000 Hz")
P = max(1, math.floor(200e6 / (2.0 * f) - 3.5))
print("%.0f" % (200e6 / (2.0 * P + 8)))
EOF
)

# lowest ODD harmonic >= 50 MHz (RTL-SDR sweet spot)
HN=$(( ((50000000 + ACTUAL - 1) / ACTUAL) | 1 ))
HARM=$((HN * ACTUAL))

make_samplerf()
{
	python3 - "$CARRIER" "$DEV" "$TONE" "$DUR" "$RATE" <<'EOF'
import struct, math, sys
carrier, dev, tone, dur, rate = map(float, sys.argv[1:6])
if not math.isfinite(dur) or dur < 1/rate or not 0 < tone < rate/2:
    sys.exit("invalid duration or tone")
if not (0 < carrier - abs(dev) and carrier + abs(dev) <= 20000000):
    sys.exit("deviation outside PIO range")
record = struct.Struct('<dI4x')
for i in range(int(rate * dur)):
    d = dev * math.sin(2 * math.pi * tone * i / rate)
    sys.stdout.buffer.write(record.pack(d, 1))
EOF
}

if [ "$MODE" = "samples" ]; then
	make_samplerf
	exit 0
fi
mkdir -p .phase2
capture=$(mktemp .phase2/measurement.XXXXXXXX)
trap 'rm -f "$capture"' EXIT
if [ "$MODE" = "rx" ]; then
	# 避开接收器中心的直流分量。
	center=$((HARM + 125000))
	timeout 8 rtl_sdr -f "$center" -s 1024000 -n 2048000 - >"$capture"
	test "$(wc -c < "$capture")" -eq 4096000
	python3 ./pi5_fft_peak.py "$capture" "$center" 1024000 \
		$((HARM - 20000)) $((HARM + 20000))
	echo ">>> expect the peak at $HARM Hz (square-wave harmonic of $ACTUAL)"
	exit 0
fi

if [ "$MODE" = "selfcheck" ]; then
	echo "Pi transmitter: requested $CARRIER Hz, actual $ACTUAL Hz (square wave on GPIO4)"
	if [ -n "$HARM" ]; then
		echo "SDR target:     $HARM Hz ($HN-th harmonic)"
	fi
	make_samplerf >"$capture"
	# GPIO4 level through /dev/gpiomem0 (RIO_IN, offset 0x10008);
	# clock_gettime between MMIO reads defeats PCIe read coalescing.
	python3 - "$DUR" <<'EOF' &
import mmap, struct, sys, time, os
dur = float(sys.argv[1])
f = os.open("/dev/gpiomem0", os.O_RDWR)
m = mmap.mmap(f, 0x30000, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE)
t0 = time.monotonic()
trans = 0
prev = -1
while time.monotonic() - t0 < dur:
	lvl = (struct.unpack_from("<I", m, 0x10008)[0] >> 4) & 1
	time.clock_gettime(time.CLOCK_MONOTONIC)
	if prev >= 0 and lvl != prev:
		trans += 1
	prev = lvl
print("GPIO4 transitions counted: %d" % trans)
if trans == 0:
	sys.exit("no GPIO4 transitions detected")
EOF
	CHECKER=$!
	sleep 0.3
	echo ">>> transmitting for $DUR s..."
	sudo ./rpitx -i "$capture" -m RF -f "$CARRIER" -s "$RATE"
	wait $CHECKER
	exit 0
fi

echo "Pi transmitter: requested $CARRIER Hz, actual $ACTUAL Hz (square wave on GPIO4)"
if [ -n "$HARM" ]; then
	echo "SDR target:     $HARM Hz ($HN-th harmonic) - tune the computer SDR here"
else
	echo "note: no odd harmonic of $ACTUAL Hz lands in 50 MHz..1.7 GHz"
fi

make_samplerf >"$capture"

echo ">>> transmitting for $DUR s..."
sudo ./rpitx -i "$capture" -m RF -f "$CARRIER" -s "$RATE"

if [ "$DEV" = "0" ]; then
	echo
	echo "done. On the computer SDR, tune to $HARM Hz and look for a"
	echo "carrier (USB/LSB or CW spectrum view; peak should sit exactly"
	echo "at $HARM Hz). For a 10 MHz base the 5th/7th/9th harmonics land"
	echo "at 50/70/90 MHz."
else
	echo
	echo "done. Real FM audio only works below ~1 MHz (integer half-period"
	echo "steps); an HF-capable SDR on the computer can demodulate it at"
	echo "the base carrier $ACTUAL Hz. Above that, use dev=0 for the"
	echo "frequency-accuracy check instead."
fi
