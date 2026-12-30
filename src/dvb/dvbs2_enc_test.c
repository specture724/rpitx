/*
 * Algorithm-level checks for the C DVB-S2 encoder, at all ten short-frame
 * code rates. Bit-exactness against the original ARM32 assembly is checked
 * separately by dvbs2_oracle_test.sh, but that only covers the two rates the
 * assembly had; these checks instead prove the output is what DVB-S2 says it
 * should be, using rules written out from the standard rather than from the
 * tables the encoder uses:
 *
 *  - CRC-8: the table must equal the generator x^8+x^7+x^6+x^4+x^2+1.
 *  - BB scrambling: the table must equal the PRBS of 1+x^14+x^15 started from
 *    100101010000000, over its whole length.
 *  - PL scrambling: pl_scramble3 must equal the Rn sequence of the standard's
 *    two 18-bit LFSRs, and pl_scramble4 must be a rotation by n*90 degrees.
 *  - PLHEADER: decoding it as a receiver would - SOF, then the (64,7) PLS
 *    code - must give back the MODCOD of the rate in use, and short FECFRAME
 *    with no pilots. At 1/4 and 3/4 it must also equal the assembly's.
 *  - mode adaptation: descrambling the BBFRAME must give back BBHEADER plus a
 *    continuous [187 payload][CRC-8] stream, with SYNCD pointing at the first
 *    UP boundary in it.
 *  - BCH: the BCHFRAME must have zero syndrome at a^1..a^24 in GF(2^14),
 *    which is the definition of the t=12 short-frame code.
 *  - LDPC: the parity bits must satisfy the accumulator equations.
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

#define NPKT            400             /* per rate */
#define UP_BYTES        188
#define FRAME_BYTES     2025
#define NLDPC           16200
#define NSYM            8100            /* data symbols in a PLFRAME */
#define PLHEADER_SYM    90
#define NRATES          (int)(sizeof(dvbs2_short_rates) / sizeof(dvbs2_short_rates[0]))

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
	uchar b;
	int i, bad = 0;

	for (i = 0; i < 256; i++) {
		b = (uchar)i;
		if (crc8_table[i] != crc8_bitwise(&b, 1))
			bad++;
	}
	ok("CRC-8 table is the DVB-S2 generator polynomial", !bad);
}

/* ---------------- BB scrambling ----------------
 * 1 + x^14 + x^15, loaded with 100101010000000, output taken from the
 * feedback tap. The higher code rates use more of this table than the
 * assembly ever did, so check all of it. */
static uchar bb_scramble[sizeof(bbframe_scramble_words) / 4 * 4];

static void bb_flatten(void)
{
	unsigned i;

	for (i = 0; i < sizeof(bbframe_scramble_words) / sizeof(uint32_t); i++) {
		uint32_t w = bbframe_scramble_words[i];

		bb_scramble[i * 4 + 0] = (uchar)(w >> 0);
		bb_scramble[i * 4 + 1] = (uchar)(w >> 8);
		bb_scramble[i * 4 + 2] = (uchar)(w >> 16);
		bb_scramble[i * 4 + 3] = (uchar)(w >> 24);
	}
}

static void test_bb_scramble(void)
{
	uchar sr[15] = { 1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0 };
	unsigned i;
	int bad = 0;

	/* The table runs to a frame's worth of bytes; the words it is stored
	 * in overshoot that by three, which are zero. The longest BBFRAME is
	 * 1779 bytes, so the sequence is long enough for every rate. */
	for (i = FRAME_BYTES; i < sizeof(bb_scramble); i++)
		if (bb_scramble[i])
			bad++;

	for (i = 0; i < FRAME_BYTES; i++) {
		uchar byte = 0;
		int k;

		for (k = 0; k < 8; k++) {
			uchar fb = sr[13] ^ sr[14];

			byte = (uchar)((byte << 1) | fb);
			memmove(sr + 1, sr, 14);
			sr[0] = fb;
		}
		if (byte != bb_scramble[i])
			bad++;
	}
	ok("BB scrambling table is the PRBS of 1+x^14+x^15", !bad);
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

/* ---------------- PLHEADER, decoded as a receiver would ----------------
 * 26 SOF symbols then 64 PLS symbols, pi/2-BPSK. Unscramble the PLS, check
 * the pairs agree (b0, the pilot bit, is 0 for us), then read the message
 * straight off the Reed-Muller codeword: c[0] is the constant row and
 * c[1<<i] is that row plus row i. Re-encoding must reproduce all 32 bits. */
static int decode_plheader(const uint32_t *out, int *pls_out)
{
	static const uint32_t rm[6] = {
		0x55555555, 0x33333333, 0x0f0f0f0f,
		0x00ff00ff, 0x0000ffff, 0xffffffff
	};
	static const uint32_t scramble[2] = { 0x719d83c9, 0x53422dfa };
	uchar bit[PLHEADER_SYM];
	uint32_t sof = 0, code = 0, check = 0;
	int i, msg = 0;

	for (i = 0; i < PLHEADER_SYM; i++) {
		int w = (i / 30) * 2, b = 31 - (i % 30);
		int ib = (int)((out[w] >> b) & 1);
		int qb = (int)((out[w + 1] >> b) & 1);

		if ((i & 1) ? (ib == qb) : (ib != qb))
			return 0;               /* not pi/2-BPSK */
		bit[i] = (uchar)qb;
	}

	for (i = 0; i < 26; i++)
		sof = (sof << 1) | bit[i];
	if (sof != 0x018d2e82)
		return 0;

	for (i = 0; i < 64; i++)
		bit[26 + i] ^= (uchar)((scramble[i / 32] >> (31 - (i & 31))) & 1);
	for (i = 0; i < 32; i++) {
		if (bit[26 + 2 * i] != bit[26 + 2 * i + 1])
			return 0;               /* pilots off means equal pairs */
		code = (code << 1) | bit[26 + 2 * i];
	}

	if ((code >> 31) & 1)                   /* c[0] is the constant row */
		msg |= 1 << 5;
	for (i = 0; i < 5; i++)
		if (((code >> (31 - (1 << i))) & 1) ^ ((code >> 31) & 1))
			msg |= 1 << i;
	for (i = 0; i < 6; i++)
		if (msg & (1 << i))
			check ^= rm[i];
	if (check != code)
		return 0;

	*pls_out = 0;
	for (i = 0; i < 6; i++)
		*pls_out |= ((msg >> i) & 1) << (6 - i);
	return 1;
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

static int bch_syndromes_zero(const uchar *frame, int nbch)
{
	int j;

	for (j = 1; j <= 24; j++) {
		uint16_t a = gexp[j], r = 0;
		int i;

		for (i = 0; i < nbch; i++) {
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
static int ldpc_check(const uchar *frame, const struct dvbs2_short_rate *r)
{
	static uchar acc[NLDPC];
	int npar = NLDPC - r->kldpc;
	int i, j, k, prev = 0;

	memset(acc, 0, (size_t)npar);
	for (i = 0; i < r->kldpc; i++) {
		const uint16_t *row;

		if (!getbit(frame, i))
			continue;
		row = r->tab[i / 360];
		for (j = 0; j < row[0]; j++)
			acc[(row[1 + j] + (i % 360) * r->q) % npar] ^= 1;
	}
	for (k = 0; k < npar; k++) {
		int p = getbit(frame, r->kldpc + k);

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
	int n;

	for (n = 0; n < NSYM; n++) {
		int w = 6 + (n / 30) * 2, b = 31 - (n % 30);
		int code = (pl_scramble3[n >> 2] >> (6 - 2 * (n & 3))) & 3;
		int got = (int)((((out[w] >> b) & 1) << 1) | ((out[w + 1] >> b) & 1));
		int want = (getbit(frame, 2 * n) << 1) | getbit(frame, 2 * n + 1);

		if (rotate[(4 - code) & 3][got] != want)
			return 0;
	}
	return 1;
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
			if (MapDVBS[k] == phase[PLHEADER_SYM + n])
				dibit = k;
		code = (pl_scramble3[n >> 2] >> (6 - 2 * (n & 3))) & 3;
		sym = rotate[(4 - code) & 3][dibit];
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

static uint32_t plheader_seen[NRATES][6];       /* for the distance check */

/* Every check that depends on the code rate, run over NPKT packets. */
static void test_rate(int idx, const struct dvbs2_short_rate *r, uint32_t *iqbuf)
{
	int kbch = r->kldpc - 168, dfl = kbch - 80, dfbytes = dfl / 8;
	static int phase[PLHEADER_SYM + NSYM];
	static uchar rx[FRAME_BYTES], bb[FRAME_BYTES], rxbb[FRAME_BYTES];
	uchar pkt[UP_BYTES];
	char label[8];
	int n, nframes = 0, nrecovered = 0, nexpected = 0, bad = 0;

	sprintf(label, "%x/%x", r->fec >> 4, r->fec & 15);

	if (_dvbs2arm_control(1, (uintptr_t)iqbuf) != 0x130 ||
	    _dvbs2arm_control(2, r->fec) != r->fec ||
	    _dvbs2arm_control(3, 0x35) != 0x35 ||
	    _dvbs2arm_control(4, 0) != (uint32_t)((uint64_t)dfl * 1000000 / 8190))
		bad++;

	for (n = 0; n < NPKT; n++) {
		const uchar *frame;
		uint32_t *out;
		int f, i, syncd, want_syncd, pls;

		make_packet(pkt, n);
		memcpy(stream + n * UP_BYTES, pkt + 1, 187);
		stream[n * UP_BYTES + 187] = crc8_bitwise(pkt + 1, 187);

		out = (uint32_t *)_dvbs2arm_process_packet(pkt);
		if (!out)
			continue;
		f = nframes++;
		frame = dvbs2_debug_frame();

		/* PLHEADER must name this rate, short frames, no pilots */
		if (!decode_plheader(out, &pls) || pls != ((r->modcod << 2) | 2))
			bad++;
		memcpy(plheader_seen[idx], out, 24);
		if (r->fec == 0x14 && memcmp(out, pl_header_s14_iq, 24))
			bad++;
		if (r->fec == 0x34 && memcmp(out, pl_header_s34_iq, 24))
			bad++;

		/* undo the BB scrambling to get BBHEADER + DATAFIELD back */
		for (i = 0; i < dfbytes + 10; i++)
			bb[i] = frame[i] ^ bb_scramble[i];

		if (bb[0] != 0xf0 || bb[1] != 0x00 ||
		    bb[2] != (188 * 8) / 256 || bb[3] != (188 * 8) % 256 ||
		    bb[4] != dfl / 256 || bb[5] != dfl % 256 ||
		    bb[6] != 0x47 || bb[9] != crc8_bitwise(bb, 9))
			bad++;

		if (memcmp(bb + 10, stream + (size_t)f * dfbytes, (size_t)dfbytes))
			bad++;

		syncd = (bb[7] << 8 | bb[8]) / 8;
		for (want_syncd = 0; want_syncd < UP_BYTES; want_syncd++)
			if (((size_t)f * dfbytes + want_syncd + 1) % UP_BYTES == 0)
				break;
		if (syncd != want_syncd)
			bad++;
		nexpected += (dfbytes - want_syncd) / UP_BYTES;

		if (!bch_syndromes_zero(frame, r->kldpc))
			bad++;
		if (!ldpc_check(frame, r))
			bad++;
		if (!iq_matches_frame(out, frame))
			bad++;

		/* Receive it back: phases as dvbrf would send them, then the
		 * decoding a receiver does to find the transport stream. */
		frame_to_phases(out, phase);
		phases_to_frame(phase, rx);
		if (memcmp(rx, frame, FRAME_BYTES)) {
			bad++;
			continue;
		}
		for (i = 0; i < dfbytes + 10; i++)
			rxbb[i] = rx[i] ^ bb_scramble[i];
		if (rxbb[9] != crc8_bitwise(rxbb, 9)) {
			bad++;
			continue;
		}
		syncd = (rxbb[7] << 8 | rxbb[8]) / 8;
		for (i = syncd; i + UP_BYTES <= dfbytes; i += UP_BYTES) {
			/* [CRC-8 of the previous UP][187 bytes of this one] */
			size_t k = ((size_t)f * dfbytes + i + 1) / UP_BYTES;

			if (memcmp(rxbb + 10 + i, stream + k * UP_BYTES - 1,
				   UP_BYTES))
				bad++;
			else
				nrecovered++;
		}
	}

	if (nframes != NPKT * UP_BYTES / dfbytes || nrecovered != nexpected)
		bad++;
	printf("  %-4s Kbch %5d  DFL %5d  %3d frames  %4d UPs recovered   %s\n",
	       label, kbch, dfl, nframes, nrecovered, bad ? "FAIL" : "PASS");
	if (bad)
		fails++;
}

int main(void)
{
	static uint32_t iqbuf[4 * 2208 / 4];
	int i, j, d, dmin = 64;

	printf("DVB-S2 encoder checks\n");
	gfinit();
	bb_flatten();
	test_crc8();
	test_bb_scramble();
	test_scramble_sequence();
	test_scramble_rotation();

	printf("\n");
	for (i = 0; i < NRATES; i++)
		test_rate(i, &dvbs2_short_rates[i], iqbuf);
	printf("\n");

	/* The PLS code is a (64,7) with minimum distance 32, so a receiver
	 * must see any two rates that far apart. */
	for (i = 0; i < NRATES; i++)
		for (j = i + 1; j < NRATES; j++) {
			const uint32_t *a = plheader_seen[i], *b = plheader_seen[j];
			int n;

			for (d = 0, n = 0; n < PLHEADER_SYM; n++) {
				int w = (n / 30) * 2, sh = 31 - (n % 30);

				if (((a[w] >> sh) & 1) != ((b[w] >> sh) & 1) ||
				    ((a[w + 1] >> sh) & 1) != ((b[w + 1] >> sh) & 1))
					d++;
			}
			if (d < dmin)
				dmin = d;
		}
	ok("PLHEADERs of any two rates differ in 32 symbols", dmin == 32);

	printf("\n%d rates x %d packets, %d failures\n", NRATES, NPKT, fails);
	return fails != 0;
}
