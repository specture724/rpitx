# DVB-S2 off the ARM32 assembly

`dvbs2arm_1v30.s` (G4EWJ, v1.30) was the last 32-bit ARM assembly in the tree,
so `-m dvbs2` did not build on a 64-bit Pi. `dvbs2_enc.c` replaces it and is
bit-identical to it. The assembly stays in the tree as the reference the C was
derived from, and as the oracle the tests still run against.

This document is how that was worked out, since the assembly - not the
standard - is the specification the receiver population expects.

## Why this is tractable

It is not a full DVB-S2 encoder. Its own header limits it to:

* **short frames only** (N_ldpc = 16200)
* **QPSK only**
* **FEC 1/4 and 3/4 only**
* rolloff 0.20 / 0.25 / 0.35 (only affects one BBHEADER field)

So only two LDPC tables are needed, not the whole standard's set.

Bit budget for FEC 3/4 short, confirmed against the running encoder:

| field | bits | bytes | offset in `frame` |
|---|---|---|---|
| BBHEADER | 80 | 10 | 0 |
| DATAFIELD | 11632 | 1454 | 10 |
| BBFRAME | 11712 | 1464 | - |
| BCH parity | 168 | 21 | 1464 |
| BCHFRAME | 11880 | 1485 | - |
| LDPC parity | 4320 | 540 | 1485 |
| FECFRAME | 16200 | 2025 | - |
| PLHEADER | 180 | - | prepended as IQ |
| PLFRAME | 16380 | - | 8190 QPSK symbols |

For FEC 1/4 the same table reads 2992 / 3072 / 3240 bits, with 12960 LDPC
parity bits.

## The oracle

The Pi 5's Cortex-A76 runs AArch32 at EL0, so the original assembly can be
built with `arm-linux-gnueabihf-gcc -marm` and executed natively, giving a
byte-exact reference to diff against - the same technique that verified the
DVB-S rewrite. `dvbs2_oracle_test.sh` does exactly that: it builds both
encoders, feeds them the same 2000 packets, and compares the IQ output for
every FEC and rolloff combination.

Two things are needed to assemble it, both done by the script and neither
changing any instruction:

* prepend `.arm` and `.syntax divided` (it uses the two-operand shift form,
  e.g. `orr r1,r2,lsr#24`, which unified syntax rejects)
* add `.global` for any internal label you want to inspect

Compare the **IQ buffers**, not the frame buffer. `ldpcs_encode` cannot be
driven in isolation either - it works through pointers `_dvbs2arm_control`
sets up, so passing your own buffer does nothing.

### The frame buffer lies once the call returns

Reading the assembly's `frame` global after `_dvbs2arm_process_packet`
returns does *not* give you the frame it just returned. The packet that
completes a frame usually overflows it, and those overflow bytes are copied
to the start of the next datafield - i.e. over `frame+10` - before the call
returns. What you read back is the current FECFRAME with its first *n* -
50, on the first 3/4 frame - datafield bytes already replaced by the next
frame's. An earlier reading of this as "uninitialised buffer content" was
wrong; the buffer is `.space` in `.data` and starts as zeros.

`dvbs2_enc.c` therefore takes its `dvbs2_debug_frame()` snapshot inside
`emit_frame`, while the frame is still intact.

## Output format

`_dvbs2arm_process_packet` returns 0 until a frame is ready, then a pointer to
546 words: 273 (I, Q) pairs, each carrying 30 symbols in bits 31..2, MSB
first. 90 PLHEADER symbols + 8100 data symbols = 8190. The four output buffers
are **2208 bytes apart**, not 546*4 = 2184.

## Mode adaptation

Each user packet contributes 188 bytes to a continuous datafield stream:

```
[ this UP's 187 payload bytes ][ CRC-8 of those 187 bytes ]
```

The sync byte is dropped and the CRC-8 (`crc8_table`, generator
x^8+x^7+x^6+x^4+x^2+1) lands in the sync-byte slot of the *next* packet, which
is what the standard asks for. `SYNCD` then points at that CRC byte, the first
UP boundary in the datafield; the assembly computes it as
`(previous frame's overflow count - 1) mod 188` bits, read *before* the new
overflow count is stored.

## BBHEADER, read back from the oracle

For FEC 3/4, rolloff 0.35, TS input:

```
MATYPE1 = 0xf0   TS/GS=3 SIS/MIS=1 CCM/ACM=1 ISSYI=0 NPD=0 RO=0
MATYPE2 = 0x00
UPL     = 1504   (188 bytes)
DFL     = 11632
SYNC    = 0x47
SYNCD   = varies
CRC-8   = over the first 9 header bytes, same crc8_table
```

`_dvbs2arm_control(4,0)` returns DFL bits per PLFRAME symbol scaled by 1e6 -
11632/8190 = 1420268 for 3/4, 2992/8190 = 365323 for 1/4. There is no 188/187
correction in it.

## Tables

`gen_dvbs2_tables.py` produces `dvbs2_tables.h`. Everything except the LDPC
tables is lifted from the assembly, so the C encoder uses identical data:

* `crc8_table` (256 bytes)
* `bbframe_scramble_table` (507 words)
* `bch_s168_table` (2048 words - 256 entries of 6 used words + 2 padding)
* `symbols_scramble_table3` / `4` (PL scrambler)
* `PL_HEADER_S34_IQ` / `PL_HEADER_S14_IQ` (precomputed PLHEADER as IQ words)

The LDPC tables cannot be taken from the assembly - `ldpc_parameters_s34` fuses
addresses with pointers to specialised unrolled routines. They come from GNU
Radio gr-dtv (`ldpc_tab_1_4S[9][13]`, `ldpc_tab_3_4S[33][13]`, GPL-3.0), which
is licence-compatible. They were cross-checked: the first column of the
assembly's `ldpc_parameters_s34` is `3, 3198, 478, 4207, 1481, ...`, which is
exactly `ldpc_tab_3_4S[0]` after its leading degree count of 12.

`dvbs2_enc_test.c` re-derives the borrowed tables from the standard rather
than trusting them: `symbols_scramble_table3` is checked against the Rn
sequence of the standard's two 18-bit LFSRs (all 8100 codes), and
`symbols_scramble_table4` against "rotate the symbol by n*90 degrees" (all 256
entries).

## Where the C differs from the assembly internally

Same output, different route:

* **BCH** is the same byte-at-a-time table step, held as one byte plus five
  32-bit words, including the byte-reversed store.
* **LDPC** is the standard accumulate - information bit `i` in group
  `g = i/360` with `m = i%360` XORs into parity positions
  `(tab[g][j] + m*q) mod (N-K)`, then a running `p[k] ^= p[k-1]` sweep, with
  `q = (N-K)/360` = 12 for 3/4 short and 36 for 1/4. The assembly instead
  runs unrolled per-table-entry routines into an intermediate array, reformats
  it, and does the running XOR through a 512-entry byte table.
* **PL scramble and IQ split** follow the assembly's structure directly,
  because the packing is not symmetric: 15 input bytes make 60 symbols and
  two 30-symbol word pairs, so the accumulator is emitted mid-group with two
  surplus bits carried into the second word.

## Verification

Two independent checks, both in this directory:

* `./dvbs2_oracle_test.sh` - IQ output identical to the assembly's for
  2000 packets x {1/4, 3/4} x {0.35, 0.25, 0.20}. Needs
  `gcc-arm-linux-gnueabihf` and an ARM host.
* `cc -O2 -o dvbs2_enc_test dvbs2_enc_test.c dvbs2_enc.c && ./dvbs2_enc_test` -
  properties written from the standard: CRC-8 generator, the datafield
  stream and SYNCD, zero BCH syndrome at a^1..a^24 in GF(2^14), the LDPC
  parity-check equations, the PL scrambling sequence, the SOF in the
  PLHEADER, and the IQ words derotating back to the FECFRAME. The last check
  is a loopback: it maps the words to carrier phases the way `dvbrf` does,
  then decodes those phases the way a receiver would - PLHEADER off, PL
  descramble, BB descramble, follow SYNCD - and compares the transport stream
  that comes out with the one that went in. Portable, no assembly needed.

Nothing has been transmitted on air.

## dvbrf options

`-c` selects the code rate (`1/4` or `3/4`) and `-r` the rolloff (`0.35`,
`0.25`, `0.20`). Both were previously parsed and then ignored on the DVB-S2
path, which hardcoded 3/4 and 0.35; an unsupported rate now stops with a
message instead of transmitting something the user did not ask for.
