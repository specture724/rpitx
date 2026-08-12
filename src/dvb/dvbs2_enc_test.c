/*
 * Algorithm-level checks for the C DVB-S2 encoder. Bit-exactness against the
 * original ARM32 assembly is checked separately (see DVBS2_PORT_NOTES.md);
 * these checks instead prove the output is what DVB-S2 says it should be,
 * using rules written out from the standard rather than from the tables:
 *
 *  - CRC-8: the table must equal the generator x^8+x^7+x^6+x^4+x^2+1.
 *  - mode adaptation: descrambling the BBFRAME must give back BBHEADER plus a
 *    continuous [187 payload][CRC-8] stream, with SYNCD pointing at the first
 *    UP boundary in it.
 *  - BCH: the BCHFRAME must have zero syndrome at a^1..a^24 in GF(2^14),
 *    which is the definition of the t=12 short-frame code.
 *  - LDPC: the parity bits must satisfy the accumulator equations.
 *  - PL scrambling: pl_scramble3 must equal the Rn sequence of the standard's
 *    two 18-bit LFSRs, and pl_scramble4 must be a rotation by n*90 degrees.
 *  - PLHEADER: its first 26 symbols must be the SOF, pi/2-BPSK mapped.
 *  - output: derotating the IQ words must give the FECFRAME back.
 *  - loopback: mapping the IQ words to phases the way dvbrf does, then
 *    decoding those phases the way a receiver would - PLHEADER off, PL
 *    descramble, BB descramble, follow SYNCD - must give the transport
 *    stream back, packet for packet.
 *
 * Build: cc -O2 -o dvbs2_enc_test dvbs2_enc_test.c dvbs2_enc.c
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "dvbs2_tables.h"

typedef unsigned char uchar;

extern uint32_t _dvbs2arm_control(uint32_t command, uintptr_t param1);
extern uchar *_dvbs2arm_process_packet(uchar *packet188);
extern const uchar *dvbs2_debug_frame(void);

#define NPKT            400
#define UP_BYTES        188
#define FRAME_BYTES     2025
#define KBCH            11712                   /* FEC 3/4 short */
#define NBCH            11880
#define DFBYTES         1454
#define NSYM            8100

static int fails;

static void ok(const char *what, int cond)
{
	printf("  %-54s %s\n", what, cond ? "PASS" : "FAIL");
	if (!cond)
		fails++;
}

static int getbit(const uchar *b, int i)
{
	return (b[i >> 3] >> (7 - (i & 7))) & 1;
}

/* ---------------- CRC-8 ---------------- */

static uchar crc8_bitwise(const uchar *p, int n)
{
	uchar r = 0;
	int i, k;

	for (i = 0; i < n; i++)
		for (k = 7; k >= 0; k--) {
			int fb = (r >> 7) ^ ((p[i] >> k) & 1);

			r = (uchar)(r << 1);
			if (fb)
				r ^= 0xd5;      /* x^8+x^7+x^6+x^4+x^2+1 */
		}
	return r;
}

static void test_crc8(void)
{
	uchar b = 0;
	int i, bad = 0;

	for (i = 0; i < 256; i++) {
		b = (uchar)i;
		if (crc8_table[i] != crc8_bitwise(&b, 1))
			bad++;
	}
	ok("CRC-8 table is the DVB-S2 generator polynomial", !bad);
}

/* ---------------- PL scrambling sequence ---------------- */

/* Rn from the standard's two 18-bit LFSRs, gold code index 0. */
static void test_scramble_sequence(void)
{
	static uchar x[262143 + 18], y[262143 + 18];
	int i, bad = 0;

	x[0] = 1;
	for (i = 0; i < 18; i++)
		y[i] = 1;
	for (i = 0; i + 18 < (int)sizeof(x); i++) {
		x[i + 18] = x[i + 7] ^ x[i];
		y[i + 18] = y[i + 10] ^ y[i + 7] ^ y[i + 5] ^ y[i];
	}

	for (i = 0; i < NSYM; i++) {
		int j = (i + 131072) % 262143;
		int rn = 2 * (x[j] ^ y[j]) + (x[i] ^ y[i]);

		if (((pl_scramble3[i >> 2] >> (6 - 2 * (i & 3))) & 3) != rn)
			bad++;
	}
	ok("pl_scramble3 is the Rn sequence of the standard", !bad);
}

/* QPSK Gray map: 00 = pi/4, 01 = -pi/4, 10 = 3pi/4, 11 = 5pi/4. Scrambling
 * rotates a symbol by n*90 degrees, which permutes the bits like this. */
static const uchar rotate[4][4] = {
	{ 0, 1, 2, 3 },         /* 0 degrees:   unchanged        */
	{ 2, 0, 3, 1 },         /* 90 degrees:  00->10 01->00 .. */
	{ 3, 2, 1, 0 },         /* 180 degrees                   */
	{ 1, 3, 0, 2 },         /* 270 degrees                   */
};

static void test_scramble_rotation(void)
{
	int idx, bad = 0;

	for (idx = 0; idx < 256; idx++) {
		int ca = (idx >> 6) & 3, cb = (idx >> 4) & 3;
		int sa = (idx >> 2) & 3, sb = idx & 3;
		int ra = rotate[ca][sa], rb = rotate[cb][sb];
		int want = ((ra & 2) << 2) | ((rb & 2) << 1) |
			   ((ra & 1) << 1) | (rb & 1);

		if (pl_scramble4[idx] != want)
			bad++;
	}
	ok("pl_scramble4 rotates each symbol by its code", !bad);
}

/* ---------------- PLHEADER ---------------- */

/* The first 26 symbols are the SOF, pi/2-BPSK: even symbols sit on the
 * pi/4 diagonal, odd ones on the 3pi/4 diagonal, and the bit is the Q bit. */
static void test_plheader_sof(void)
{
	const uint32_t sof = 0x018d2e82;
	const uint32_t *hdr[2] = { pl_header_s34_iq, pl_header_s14_iq };
	int h, bad = 0;

	for (h = 0; h < 2; h++) {
		uint32_t got = 0;
		int i;

		for (i = 0; i < 26; i++) {
			int ib = (hdr[h][0] >> (31 - i)) & 1;
			int qb = (hdr[h][1] >> (31 - i)) & 1;

			if ((i & 1) ? (ib == qb) : (ib != qb))
				bad++;  /* off the expected diagonal */
			got = (got << 1) | (uint32_t)qb;
		}
		if (got != sof)
			bad++;
	}
	ok("PLHEADER starts with the SOF in pi/2-BPSK", !bad);
}

/* ---------------- BCH ---------------- */

/* GF(2^14) with 1+x+x^3+x^5+x^14, the short-frame field. */
static uint16_t gexp[16383 * 2], glog[16384];

static void gfinit(void)
{
	unsigned x = 1;
	int i;

	for (i = 0; i < 16383; i++) {
		gexp[i] = (uint16_t)x;
		glog[x] = (uint16_t)i;
		x <<= 1;
		if (x & 0x4000)
			x ^= 0x402b;
	}
	for (i = 16383; i < 16383 * 2; i++)
		gexp[i] = gexp[i - 16383];
}

static uint16_t gmul(uint16_t a, uint16_t b)
{
	return (!a || !b) ? 0 : gexp[glog[a] + glog[b]];
}

static int bch_syndromes_zero(const uchar *frame)
{
	int j;

	for (j = 1; j <= 24; j++) {
		uint16_t a = gexp[j], r = 0;
		int i;

		for (i = 0; i < NBCH; i++) {
			r = gmul(r, a);
			if (getbit(frame, i))
				r ^= 1;
		}
		if (r)
			return 0;
	}
	return 1;
}

/* ---------------- LDPC ---------------- */

/* Accumulate the information bits over the code's address table, then check
 * that it equals p[k] ^ p[k-1] - the parity-check form of the encoding. */
static int ldpc_check(const uchar *frame)
{
	static uchar acc[4320];
	int npar = 4320, q = 12;
	int i, j, k, prev = 0;

	memset(acc, 0, sizeof(acc));
	for (i = 0; i < NBCH; i++) {
		const uint16_t *row;

		if (!getbit(frame, i))
			continue;
		row = ldpc_tab_3_4S[i / 360];
		for (j = 0; j < row[0]; j++)
			acc[(row[1 + j] + (i % 360) * q) % npar] ^= 1;
	}
	for (k = 0; k < npar; k++) {
		int p = getbit(frame, NBCH + k);

		if (acc[k] != (p ^ prev))
			return 0;
		prev = p;
	}
	return 1;
}

/* ---------------- output format ---------------- */

/* Undo the PL scrambling on the IQ words and check the FECFRAME comes back. */
static int iq_matches_frame(const uint32_t *out, const uchar *frame)
{
	static const uchar unrotate[4][4] = {
		{ 0, 1, 2, 3 }, { 1, 3, 0, 2 }, { 3, 2, 1, 0 }, { 2, 0, 3, 1 },
	};
	int n;

	for (n = 0; n < NSYM; n++) {
		int w = 6 + (n / 30) * 2, b = 31 - (n % 30);
		int code = (pl_scramble3[n >> 2] >> (6 - 2 * (n & 3))) & 3;
		int got = (int)((((out[w] >> b) & 1) << 1) | ((out[w + 1] >> b) & 1));
		int want = (getbit(frame, 2 * n) << 1) | getbit(frame, 2 * n + 1);

		if (unrotate[code][got] != want)
			return 0;
	}
	return memcmp(out, pl_header_s34_iq, 6 * 4) == 0;
}

/* ---------------- receiver-side loopback ----------------
 * dvbrf turns each (I,Q) pair into one of 4 carrier phases with this table,
 * so start from the phases rather than the words: everything the transmitter
 * does after the encoder is then included in the check. */
static const int MapDVBS[4] = { 0, 3, 1, 2 };   /* 0, -pi/2, pi/2, pi */

static void frame_to_phases(const uint32_t *out, int *phase)
{
	int i, j, n = 0;

	for (i = 0; i < 546 / 2; i++)
		for (j = 31; j > 1; j--)
			phase[n++] = MapDVBS[(((out[2 * i] >> j) & 1) << 1) |
					     ((out[2 * i + 1] >> j) & 1)];
}

/* Phases back to the 2025 FECFRAME bytes: drop the PLHEADER, undo the map,
 * undo the PL scrambling. */
static void phases_to_frame(const int *phase, uchar *frame)
{
	int n, k;

	memset(frame, 0, FRAME_BYTES);
	for (n = 0; n < NSYM; n++) {
		int dibit = -1, code, sym;

		for (k = 0; k < 4; k++)
			if (MapDVBS[k] == phase[90 + n])
				dibit = k;
		code = (pl_scramble3[n >> 2] >> (6 - 2 * (n & 3))) & 3;
		sym = rotate[(4 - code) & 3][dibit];    /* rotate back */
		frame[n >> 2] |= (uchar)(sym << (6 - 2 * (n & 3)));
	}
}

/* ---------------- the encoder, driven end to end ---------------- */

static uchar stream[NPKT * UP_BYTES];           /* datafield bytes expected */

static void make_packet(uchar *p, int n)
{
	static uint32_t st = 12345;
	int i;

	p[0] = 0x47;
	for (i = 1; i < UP_BYTES; i++) {
		st = st * 1103515245u + 12345u;
		p[i] = (uchar)((st >> 16) ^ (unsigned)(n * 31 + i));
	}
}

int main(void)
{
	static uint32_t iqbuf[4 * 2208 / 4];
	static int phase[90 + NSYM];
	static uchar rx[FRAME_BYTES], rxbb[DFBYTES + 10];
	uchar bb[DFBYTES + 10];
	uchar pkt[UP_BYTES];
	int n, nframes = 0, nrecovered = 0, nexpected = 0;
	int hdr_bad = 0, df_bad = 0, syncd_bad = 0, bch_bad = 0;
	int ldpc_bad = 0, iq_bad = 0, rx_bad = 0;

	printf("DVB-S2 encoder checks\n");
	gfinit();
	test_crc8();
	test_scramble_sequence();
	test_scramble_rotation();
	test_plheader_sof();

	_dvbs2arm_control(1, (uintptr_t)iqbuf);
	_dvbs2arm_control(2, 0x34);
	_dvbs2arm_control(3, 0x35);
	ok("efficiency is DFL bits per PLFRAME symbol",
	   _dvbs2arm_control(4, 0) == 1420268);

	for (n = 0; n < NPKT; n++) {
		const uchar *frame;
		uint32_t *out;
		int f, i, syncd, want_syncd;

		make_packet(pkt, n);
		memcpy(stream + n * UP_BYTES, pkt + 1, 187);
		stream[n * UP_BYTES + 187] = crc8_bitwise(pkt + 1, 187);

		out = (uint32_t *)_dvbs2arm_process_packet(pkt);
		if (!out)
			continue;
		f = nframes++;
		frame = dvbs2_debug_frame();

		/* undo the BB scrambling to get BBHEADER + DATAFIELD back */
		for (i = 0; i < DFBYTES + 10; i++)
			bb[i] = frame[i] ^ (uchar)(bbframe_scramble_words[i / 4] >>
						   (8 * (i % 4)));

		if (bb[0] != 0xf0 || bb[1] != 0x00 ||
		    bb[2] != (188 * 8) / 256 || bb[3] != (188 * 8) % 256 ||
		    bb[4] != 11632 / 256 || bb[5] != 11632 % 256 ||
		    bb[6] != 0x47 || bb[9] != crc8_bitwise(bb, 9))
			hdr_bad++;

		if (memcmp(bb + 10, stream + (size_t)f * DFBYTES, DFBYTES))
			df_bad++;

		syncd = (bb[7] << 8 | bb[8]) / 8;
		for (want_syncd = 0; want_syncd < UP_BYTES; want_syncd++)
			if (((size_t)f * DFBYTES + want_syncd + 1) % UP_BYTES == 0)
				break;
		if (syncd != want_syncd)
			syncd_bad++;
		nexpected += (DFBYTES - want_syncd) / UP_BYTES;

		if (!bch_syndromes_zero(frame))
			bch_bad++;
		if (!ldpc_check(frame))
			ldpc_bad++;
		if (!iq_matches_frame(out, frame))
			iq_bad++;

		/* Receive it back: phases as dvbrf would send them, then the
		 * decoding a receiver does to find the transport stream. */
		frame_to_phases(out, phase);
		phases_to_frame(phase, rx);
		if (memcmp(rx, frame, FRAME_BYTES)) {
			rx_bad++;
			continue;
		}
		for (i = 0; i < DFBYTES + 10; i++)
			rxbb[i] = rx[i] ^ (uchar)(bbframe_scramble_words[i / 4] >>
						  (8 * (i % 4)));
		if (rxbb[9] != crc8_bitwise(rxbb, 9)) {
			rx_bad++;
			continue;
		}
		syncd = (rxbb[7] << 8 | rxbb[8]) / 8;
		for (i = syncd; i + UP_BYTES <= DFBYTES; i += UP_BYTES) {
			/* [CRC-8 of the previous UP][187 bytes of this one] */
			size_t k = ((size_t)f * DFBYTES + i + 1) / UP_BYTES;

			if (memcmp(rxbb + 10 + i, stream + k * UP_BYTES - 1,
				   UP_BYTES))
				rx_bad++;
			else
				nrecovered++;
		}
	}

	ok("frame cadence: one per 1454 datafield bytes",
	   nframes == NPKT * UP_BYTES / DFBYTES);
	ok("BBHEADER fields and CRC-8", nframes && !hdr_bad);
	ok("DATAFIELD is the [187 payload][CRC-8] stream", nframes && !df_bad);
	ok("SYNCD points at the first UP boundary", nframes && !syncd_bad);
	ok("BCHFRAME has zero syndrome at a^1..a^24", nframes && !bch_bad);
	ok("LDPC parity satisfies the check equations", nframes && !ldpc_bad);
	ok("IQ words derotate back to the FECFRAME", nframes && !iq_bad);
	ok("transmitted phases decode back to the transport stream",
	   nframes && nrecovered == nexpected && !rx_bad);

	printf("%d frames from %d packets, %d of %d whole UPs recovered, "
	       "%d failures\n", nframes, NPKT, nrecovered, nexpected, fails);
	return fails != 0;
}
