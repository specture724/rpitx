#!/bin/sh
# Compare dvbs2_enc.c against the ARM32 assembly it replaces.
#
# A Pi 5 (Cortex-A76) still runs AArch32 at EL0, so dvbs2arm_1v30.s can be
# assembled and executed natively next to the C and the two outputs diffed.
# Needs the armhf cross compiler:
#
#     sudo apt install gcc-arm-linux-gnueabihf
#
# Two lines have to be prepended to the assembly to get it through the
# assembler: .arm because the default is Thumb, and .syntax divided because it
# uses the two-operand shift form (orr r1,r2,lsr#24) that unified syntax
# rejects. Nothing else about it is changed.

set -e
cd "$(dirname "$0")"
CROSS=${CROSS:-arm-linux-gnueabihf-gcc}
mkdir -p ../../.phase2
export TMPDIR="$(cd ../../.phase2 && pwd)"
TMP=$(mktemp -d "$TMPDIR/dvb.XXXXXXXX")
trap 'rm -rf "$TMP"' EXIT

$CROSS -marm -O2 -static -o "$TMP/s-arm" dvbs_oracle_test.c reference.S
${CC:-cc} -O2 -Wall -o "$TMP/s-c" dvbs_oracle_test.c dvbs_enc.c
"$TMP/s-arm" > "$TMP/s-arm.bin"
"$TMP/s-c" > "$TMP/s-c.bin"
test "$(wc -c < "$TMP/s-c.bin")" -eq 408000
cmp "$TMP/s-arm.bin" "$TMP/s-c.bin"
echo "DVB-S: 2000 packets identical"

$CROSS -marm -O2 -static -DORACLE -DDVBS2 -o "$TMP/oracle" dvbs2_oracle_test.c reference.S
${CC:-cc} -O2 -Wall -o "$TMP/cenc" dvbs2_oracle_test.c dvbs2_enc.c

rc=0
for fec in 34 14; do
	for ro in 35 25 20; do
		printf 'asm  '; "$TMP/oracle" $fec $ro "$TMP/a.iq"
		printf 'C    '; "$TMP/cenc"   $fec $ro "$TMP/c.iq"
		if cmp -s "$TMP/a.iq" "$TMP/c.iq"; then
			echo "     fec $fec rolloff $ro: identical"
		else
			echo "     fec $fec rolloff $ro: MISMATCH"
			cmp "$TMP/a.iq" "$TMP/c.iq" || true
			rc=1
		fi
	done
done
exit $rc
