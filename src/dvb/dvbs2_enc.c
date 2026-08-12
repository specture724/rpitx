/*
 * DVB-S2 short-frame QPSK encoder in portable C.
 *
 * Replaces dvbs2arm_1v30.s (G4EWJ), which is 32-bit ARM assembly and so does
 * not build on a 64-bit Pi. Same external API, so dvbrf is unchanged.
 *
 * Scope matches the assembly's, which is far narrower than "DVB-S2":
 * short frames (N_ldpc = 16200), QPSK, and FEC 1/4 or 3/4 only.
 *
 * The tables come from dvbs2_tables.h - see gen_dvbs2_tables.py and
 * DVBS2_PORT_NOTES.md for where each one comes from and how the behaviour
 * here was derived from the assembly rather than guessed. The output is
 * bit-identical to the assembly's, checked frame by frame against it running
 * in AArch32 on the same Pi.
 */

#include <string.h>
#include <stdint.h>

#include "dvbs2_tables.h"

typedef unsigned char uchar;

#define UP_BYTES        188
#define UP_PAYLOAD      187
#define NLDPC           16200
#define PLHEADER_SYM    90
#define FRAME_SYM       (PLHEADER_SYM + NLDPC / 2)      /* 8190 QPSK symbols */
#define OUT_WORDS       546                             /* 273 (I,Q) pairs */
#define OUT_STRIDE      2208                            /* bytes per outbuffer */
#define NOUTBUF         4
#define FRAME_BYTES     (NLDPC / 8)                     /* 2025 */

/* Per-rate geometry, short frames. */
struct rate_cfg {
	int fec;                /* 0x14 or 0x34 */
	int kldpc;              /* BCHFRAME bits, = K_ldpc */
	int bbframe_bits;       /* kldpc - 168 */
	int dfl;                /* bbframe_bits - 80 */
	const uint16_t (*tab)[13];
};

static const struct rate_cfg cfg_1_4 = { 0x14, 3240, 3072, 2992, ldpc_tab_1_4S };
static const struct rate_cfg cfg_3_4 = { 0x34, 11880, 11712, 11632, ldpc_tab_3_4S };

static const struct rate_cfg *cfg = &cfg_3_4;
static int rolloff_code;                /* 0 = 0.35, 1 = 0.25, 2 = 0.20 */
static uchar *outbuf_base;
static int outbuf_number;

/* The datafield is a continuous byte stream and a user packet may straddle
 * frames, so the bytes that do not fit are carried into the next one. Their
 * count is also what SYNCD is derived from. */
static int df_fill;
static int prev_overflow;

static uchar frame[FRAME_BYTES + 64];   /* BBHEADER | DATAFIELD | BCH | LDPC */
#define DATAFIELD (frame + 10)

/* The finished FECFRAME, kept for dvbs2_enc_test.c: by the time a caller sees
 * the frame the bytes of the next one have already started landing on top of
 * the datafield, so the copy has to be taken while it is still intact. */
static uchar last_frame[FRAME_BYTES];

const uchar *dvbs2_debug_frame(void) { return last_frame; }

/* ---------------- CRC-8 (same table the assembly uses) ---------------- */

static uchar crc8(const uchar *p, int n)
{
	uchar c = 0;

	while (n--)
		c = crc8_table[c ^ *p++];
	return c;
}

/* ---------------- BB scrambling ----------------
 * The assembly XORs 32-bit words; on a little-endian machine that is byte i
 * of the word taken from bits 8*(i%4), so flatten the table the same way. */
static uchar bb_scramble[sizeof(bbframe_scramble_words) / 4 * 4];

static void bb_scramble_init(void)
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

/* ---------------- BCH ----------------
 * 168-bit remainder held as one high byte plus five 32-bit words, stepped a
 * byte at a time through bch_s168_table (256 entries of 8 words, 6 used).
 * This mirrors the assembly exactly, including the byte-reversed store. */
static void bch_encode(uchar *bbframe, int nbytes)
{
	uint32_t r0 = 0, r1 = 0, r2 = 0, r3 = 0, r4 = 0, r5 = 0;
	uchar *out = bbframe + nbytes;
	uint32_t w[5];
	int i, k;

	for (i = 0; i < nbytes; i++) {
		const uint32_t *t = &bch_s168_table[((bbframe[i] ^ r0) & 0xff) * 8];
		uint32_t n0, n1, n2, n3, n4, n5;

		n0 = (r1 >> 24) ^ t[0];
		n1 = ((r1 << 8) | (r2 >> 24)) ^ t[1];
		n2 = ((r2 << 8) | (r3 >> 24)) ^ t[2];
		n3 = ((r3 << 8) | (r4 >> 24)) ^ t[3];
		n4 = ((r4 << 8) | (r5 >> 24)) ^ t[4];
		n5 = (r5 << 8) ^ t[5];
		r0 = n0; r1 = n1; r2 = n2; r3 = n3; r4 = n4; r5 = n5;
	}

	*out++ = (uchar)r0;
	w[0] = r1; w[1] = r2; w[2] = r3; w[3] = r4; w[4] = r5;
	for (k = 0; k < 5; k++) {
		*out++ = (uchar)(w[k] >> 24);
		*out++ = (uchar)(w[k] >> 16);
		*out++ = (uchar)(w[k] >> 8);
		*out++ = (uchar)(w[k] >> 0);
	}
}

/* ---------------- LDPC ----------------
 * Standard DVB-S2 accumulate: information bit i in group i/360 with m = i%360
 * contributes to parity positions (tab[group][j] + m*q) mod (N-K), and a final
 * running XOR turns the accumulator into the parity bits. The assembly gets
 * there by a different route - unrolled per-table-entry routines writing an
 * intermediate array, then a byte-wide table for the running XOR - but the
 * result is the same. */
static uchar parity[NLDPC - 3240];      /* largest N-K of the two rates */

static int getbit(const uchar *b, int i)
{
	return (b[i >> 3] >> (7 - (i & 7))) & 1;
}

static void setbit(uchar *b, int i, int v)
{
	if (v)
		b[i >> 3] |= (uchar)(0x80 >> (i & 7));
	else
		b[i >> 3] &= (uchar)~(0x80 >> (i & 7));
}

static void ldpc_encode(uchar *bchframe)
{
	int npar = NLDPC - cfg->kldpc;
	int q = npar / 360;
	int i, j, k;

	memset(parity, 0, (size_t)npar);

	for (i = 0; i < cfg->kldpc; i++) {
		const uint16_t *row;
		int deg, m;

		if (!getbit(bchframe, i))
			continue;
		row = cfg->tab[i / 360];
		deg = row[0];
		m = i % 360;
		for (j = 0; j < deg; j++) {
			int a = (row[1 + j] + m * q) % npar;

			parity[a] ^= 1;
		}
	}

	for (k = 1; k < npar; k++)
		parity[k] ^= parity[k - 1];

	for (k = 0; k < npar; k++)
		setbit(bchframe, cfg->kldpc + k, parity[k]);
}

/* ---------------- PL framing ----------------
 * The frame holds 4 QPSK symbols per byte as IQIQIQIQ. pl_scramble3 holds the
 * matching 4 scrambling codes per byte, 2 bits each, and pl_scramble4 turns a
 * (2 codes, 2 symbols) nibble pair into 4 output bits ....IIQQ.
 *
 * Output is 30 symbols per word in bits 31..2, I and Q in separate words - the
 * format dvbrf feeds to the phase sender. 15 input bytes (60 symbols) make two
 * such word pairs, so the accumulator is emitted mid-byte-group with its two
 * surplus bits carried into the second word. */
static void build_outbuffer(const uchar *fecframe, uint32_t *out)
{
	const uint32_t *plh = (cfg->fec == 0x14) ? pl_header_s14_iq : pl_header_s34_iq;
	int base, k, w;

	for (w = 0; w < 6; w++)
		out[w] = plh[w];

	for (base = 0; base < FRAME_BYTES; base += 15) {
		uint32_t iw = 0, qw = 0;

		for (k = 0; k < 15; k++) {
			uchar s = pl_scramble3[base + k];
			uchar f = fecframe[base + k];
			uchar t;

			t = pl_scramble4[(s & 0xf0) | (f >> 4)];
			iw = (iw << 2) | ((uint32_t)t >> 2);
			qw = (qw << 2) | (t & 3u);

			t = pl_scramble4[((s & 0x0f) << 4) | (f & 0x0f)];
			iw = (iw << 2) | ((uint32_t)t >> 2);
			qw = (qw << 2) | (t & 3u);

			if (k != 7 && k != 14)
				continue;
			if (k == 14) {          /* only 30 bits; the first word
						 * of the pair was already 32 */
				iw <<= 2;
				qw <<= 2;
			}
			out[w++] = iw;
			out[w++] = qw;
			iw &= 3;                /* symbols 30/31, carried over */
			qw &= 3;
		}
	}
}

/* ---------------- frame assembly ---------------- */

static uint32_t *emit_frame(int overflow)
{
	int bbbytes = cfg->bbframe_bits / 8;
	uchar *h = frame;
	uint32_t *out;
	int syncd, i;

	/* SYNCD is measured from the previous frame's overflow: those bytes
	 * open this datafield, and the byte before the first fresh packet is
	 * the CRC-8 that stands in for its sync byte. */
	syncd = prev_overflow - 1;
	if (syncd < 0)
		syncd += UP_BYTES;
	syncd *= 8;

	h[0] = (uchar)(0xf0 + rolloff_code);            /* TS, SIS, CCM, RO */
	h[1] = 0x00;
	h[2] = (uchar)((UP_BYTES * 8) >> 8);
	h[3] = (uchar)(UP_BYTES * 8);
	h[4] = (uchar)(cfg->dfl >> 8);
	h[5] = (uchar)(cfg->dfl);
	h[6] = 0x47;
	h[7] = (uchar)(syncd >> 8);
	h[8] = (uchar)syncd;
	h[9] = crc8(h, 9);

	for (i = 0; i < bbbytes; i++)
		frame[i] ^= bb_scramble[i];

	bch_encode(frame, bbbytes);
	ldpc_encode(frame);
	memcpy(last_frame, frame, FRAME_BYTES);

	out = (uint32_t *)(outbuf_base + (size_t)outbuf_number * OUT_STRIDE);
	build_outbuffer(frame, out);
	outbuf_number = (outbuf_number + 1) % NOUTBUF;

	prev_overflow = overflow;
	df_fill = 0;
	return out;
}

/* ---------------- public API ---------------- */

static void reset_state(void)
{
	outbuf_number = 0;
	df_fill = 0;
	prev_overflow = 0;
}

uint32_t _dvbs2arm_control(uint32_t command, uintptr_t param1)
{
	switch (command) {
	case 1:
		if (!param1)
			return 0x0130;          /* selects DVB-S, which is
						 * handled by dvbs_enc.c */
		outbuf_base = (uchar *)param1;
		cfg = &cfg_3_4;                 /* the assembly's default */
		rolloff_code = 0;
		bb_scramble_init();
		reset_state();
		return 0x0130;                  /* report the version we replace */
	case 2:
		if (param1 == 0x14)
			cfg = &cfg_1_4;
		else if (param1 == 0x34)
			cfg = &cfg_3_4;
		else
			return 0;
		reset_state();
		return (uint32_t)param1;
	case 3:
		if (param1 == 0x35)
			rolloff_code = 0;
		else if (param1 == 0x25)
			rolloff_code = 1;
		else if (param1 == 0x20)
			rolloff_code = 2;
		else
			return 0;
		return (uint32_t)param1;
	case 4:
		/* TS bits carried per transmitted symbol, scaled by 1e6 */
		return (uint32_t)((uint64_t)cfg->dfl * 1000000 / FRAME_SYM);
	default:
		return 0;
	}
}

uchar *_dvbs2arm_process_packet(uchar *packet188)
{
	int dfbytes = cfg->dfl / 8;
	uchar up[UP_BYTES];
	uint32_t *out = 0;
	int n = 0;

	/* Mode adaptation: drop the 0x47 sync byte and append the CRC-8 of the
	 * 187 bytes that remain, so each packet contributes 188 bytes to the
	 * datafield stream. */
	memcpy(up, packet188 + 1, UP_PAYLOAD);
	up[UP_PAYLOAD] = crc8(up, UP_PAYLOAD);

	while (n < UP_BYTES) {
		int space = dfbytes - df_fill;
		int take = UP_BYTES - n;

		if (take > space)
			take = space;
		memcpy(DATAFIELD + df_fill, up + n, (size_t)take);
		df_fill += take;
		n += take;
		if (df_fill == dfbytes)
			out = emit_frame(UP_BYTES - n);
	}
	return (uchar *)out;
}

void _reverse_byte_order(void)
{
}
