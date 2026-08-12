/*
 * Driver used to prove dvbs2_enc.c bit-identical to dvbs2arm_1v30.s.
 *
 * Built twice by dvbs2_oracle_test.sh: once for AArch32 against the original
 * assembly (-DORACLE) and once natively against the C, with the same packets
 * going in. The IQ output of the two is then compared byte for byte.
 *
 * Only the IQ buffers are compared. The frame buffer cannot be: by the time
 * _dvbs2arm_process_packet returns, the leading bytes of the datafield have
 * already been overwritten with the overflow of the packet that completed the
 * frame, so what a caller can read back is part current frame, part next one.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

typedef unsigned char uchar;

extern uint32_t _dvbs2arm_control(uint32_t command, uintptr_t param1);
extern uchar *_dvbs2arm_process_packet(uchar *packet188);

#define NPKT    2000
#define OUT_WORDS 546

static void make_packet(uchar *p, int n)
{
	static uint32_t st = 12345;
	int i;

	p[0] = 0x47;
	for (i = 1; i < 188; i++) {
		st = st * 1103515245u + 12345u;
		p[i] = (uchar)((st >> 16) ^ (unsigned)(n * 31 + i));
	}
}

int main(int argc, char **argv)
{
	static uint32_t iqbuf[4 * 2208 / 4];
	uchar pkt[188];
	FILE *fi;
	int fec = (int)strtol(argv[1], 0, 16);
	int ro = (int)strtol(argv[2], 0, 16);
	int n, nframes = 0;

	if (argc != 4) {
		fprintf(stderr, "usage: %s <fec hex> <rolloff hex> <out>\n", argv[0]);
		return 2;
	}

	if (_dvbs2arm_control(1, (uintptr_t)iqbuf) != 0x130 ||
	    _dvbs2arm_control(2, (uint32_t)fec) != (uint32_t)fec ||
	    _dvbs2arm_control(3, (uint32_t)ro) != (uint32_t)ro) {
		fprintf(stderr, "control calls rejected\n");
		return 2;
	}
	printf("fec=%02x rolloff=%02x efficiency=%u ", fec, ro,
	       _dvbs2arm_control(4, 0));

	fi = fopen(argv[3], "wb");
	for (n = 0; n < NPKT; n++) {
		uchar *out;

		make_packet(pkt, n);
		out = _dvbs2arm_process_packet(pkt);
		if (!out)
			continue;
		nframes++;
		fwrite(out, 4, OUT_WORDS, fi);
	}
	fclose(fi);
	printf("frames=%d\n", nframes);
	return 0;
}
