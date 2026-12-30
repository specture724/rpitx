![rpitx banner](/doc/rpitxlogo.png)
# rpitx for Raspberry Pi 5

[简体中文](README.zh-CN.md) · [Board support](#hardware) · [Validation](PI5_VALIDATION.md) · [DVB and AM measurements](CONTINUOUS.md)

This fork ports Evariste Courjaud's **rpitx** to the Raspberry Pi 5 RP1
controller. It includes PIO and PLL transmitters, portable C encoders for
DVB-S and DVB-S2, and offline tests for modulation and file conversion.
Earlier boards retain the BCM backend.

The Pi 5 port is experimental. GPIO produces harmonics. Use suitable
filtering, attenuation and a shielded load for bench work. Transmit only
where authorized. The offline example below leaves the radio off.

## Quick start on a 64-bit Pi 5

Use Git to fetch the three pinned submodules. GitHub's source archives omit
their contents. Install the headers for the running kernel before building
the Pi 5 hardware backends.

```sh
sudo apt-get update
sudo apt-get install git build-essential libsndfile1-dev libsamplerate0-dev sox python3 python3-numpy
git clone --recurse-submodules https://github.com/specture724/rpitx.git
cd rpitx
mkdir -p .phase2
export TMPDIR="$PWD/.phase2"
make -C src -j3 all ../piofm ../pio_fsk ../piam ../pifm ../pidcf77
./pift8 -S -m 'CQ DX K1ABC FN42'
make -C src check check-iq
```

The FT8 example prints 79 tones. For an existing checkout, update the
submodule URLs and fetch the recorded revisions with

```sh
git submodule sync --recursive
git submodule update --init --recursive
```

For a system-wide installation, review [install.sh](install.sh) before
running `./install.sh`. On Pi 5 it installs dependencies and tools,
loads the external TX0 module for DVB and leaves the boot clock settings
unchanged. See [DVB setup](#dvb-on-raspberry-pi-5) for subsequent boots.

## Repositories

| Repository | Role |
| --- | --- |
| [rpitx](https://github.com/specture724/rpitx) | Applications, C encoders, scripts and tests |
| [librpitx](https://github.com/specture724/librpitx) | BCM and RP1 backends, PIO programs and TX0 |
| [ft8_lib](https://github.com/specture724/ft8_lib/tree/rpitx-compat) | C++ encoder on the `rpitx-compat` branch |
| [csdr](https://github.com/specture724/csdr) | DSP tools for the shell pipelines |

# Hardware
![bpf](/doc/bpf-warning.png)

| Raspberry Model      | Status  |
| ---------------------|:-------:|
| Pizero|OK|
| PizeroW|OK|
| PiA+|OK|
| PiB|Partial|
| PiB+|OK|
| P2B|OK|
| Pi3B|OK|
| Pi3B+|OK|
| Pi4|In beta mode|
| Pi5 | RP1 on 64-bit DragonOS, [bench results](CONTINUOUS.md) |

The BCM backend uses GPIO4, physical pin 7. Pi 5 routes the output to
GPIO4 or GPIO6, physical pin 31, depending on the mode and frequency.

# Raspberry Pi 5 (RP1) support

The Raspberry Pi 5 uses the RP1 south bridge, which drops the BCM2835
PLL/PWM/PCM DMA paths the original rpitx relies on. This fork adds RP1
backends so the most useful modes transmit again.

PIO requires access to `/dev/pio0`. Clock control uses privileged hardware access.

## Pi 5 build and verification

The build uses the headers and static archive from `src/librpitx`.
Rebuild all clients together after changing sender interfaces. The optional
ARM32 comparison requires `arm-linux-gnueabihf-gcc` and AArch32 execution
support. The FT8 comparison requires the WSJT-X `ft8code` program.

```sh
make -C src check-arm
make -C src check-ft8
```

The checks cover software timing, input validation, audio conversion and
coding. Measuring carrier accuracy, the spectrum, symbol timing at the pin
and receiver lock requires a separate RF test. See the [validation record](PI5_VALIDATION.md)
and [RTL-SDR measurements](CHAMBER.md).

| Backend | Used for | Carrier range | Timing |
|---|---|---|---|
| RP1 PIO + DMA | FM | below 1 MHz | half-periods with accumulated timing correction |
| RP1 PIO + DMA | AM/IQ | below 1 MHz | 25 Mbit/s serial output, 32-bit phase accumulator |
| RP1 PIO + DMA | FM/AM/IQ sample streams | 1 to 20 MHz inclusive | 100 Mbit/s serial output, 32-bit phase accumulator |
| `pll_video` + CPU | higher carriers and OOK/FSK bursts | up to 1.6 GHz requested | absolute deadlines |
| PIO + TX0 | DVB-S and DVB-S2 | fundamental up to 25 MHz | packed QPSK or 32-bit phase accumulator |

| Tool | Status | Notes |
|---|---|---|
| `tune`, `rpitx -m VFO` | built | fixed carrier, see routing below |
| `rpitx -m RF/RFA/IQ/IQFLOAT` | built | RF/RFA records are 16 bytes each. IQ input uses interleaved signed 16-bit or float32 pairs. |
| `piofm`, `pio_fsk` | built | PIO on GPIO4 |
| `morse`, `sendook` | built | timed OOK |
| `pocsag`, `pift8`, `corel8` | built | FSK |
| `piopera` | built | 239 amplitude symbols |
| `pisstv`, `pirtty`, `pifsq`, `pichirp`, `foxhunt` | built | FM |
| `freedv`, `pifmrds` | built | sample streams |
| `pissb`, `piam`, `pifm` | built | 48 kHz mono or stereo audio to IQ or samplerf records |
| `sendiq`, `spectrumpaint` | built | polar I/Q or frequency and amplitude |
| `dvbrf -m dvbs` | encoder checked | 2000 packets compared with ARM assembly |
| `dvbrf -m dvbs2` | encoder checked | QPSK short frames, ten code rates |

`sendiq -S` emits interleaved float32 pairs without GPIO access. Supported
input types are i16, u8, float and double. Rates above 200 kS/s and up to
3.2 MS/s use libsamplerate with a low-pass filter. The output sample rate is
the input rate divided by the smallest integer that brings it within 200 kS/s,
rounded to the nearest Hz. `rpitx -S` exports converted samples in IQ,
IQFLOAT, RF and RFA modes. See `make -C src check-iq` for examples.

For AM and OOK above 100 MHz the tool now transmits a square-wave
fundamental at the requested carrier divided by the smallest odd integer
that stays inside the RP1 GPCLK pad's 100 MHz limit, so keep the SDR
tuned to the requested carrier and receive that odd harmonic. The
tool prints the fundamental when it makes this substitution.

PIO applies pulse density modulation per 32 serial bits through 20 MHz.
Above 20 MHz, the PLL stays
locked while centered PWM controls the envelope. AM rounds eight times
the absolute input, polar IQ truncates eight times the magnitude, and
frequency/amplitude mode rounds Q. Level 0 mutes the output and levels
1 through 8 give duty cycles from 1/8 through 8/8. Measure the envelope
after filtering out the switching components. See [measurements](CONTINUOUS.md).

### DVB-S

`dvbsenco8.s` (energy dispersal, RS(204,188), convolutional interleaver) was
rewritten in C and checked bit-identical against the original assembly over
2000 packets of varied payloads, so the outer coding is unchanged - the
assembly only existed to hit 15 us/packet on a 700 MHz Pi 1.

BCM2835 clocks a serialiser at carrier times phase count and rotates a
repeating pattern. The RP1 phase sender uses GPIO4 and selects a waveform
program when the carrier and symbol timing fit the 200 MHz PIO clock.
For example, at 45 MHz and 500 kSym/s the third harmonic of 15 MHz uses
eight QPSK symbols per word. Each symbol repeats a 40-clock pattern ten
times. This mode uses 4 KiB segments and a 64 KiB DMA ring.

Other combinations use a 32-bit phase accumulator with a serial divider
of 3, 2.5 or 2, at least four bits per fundamental cycle and symbol, and
256 KiB segments in a 4 MiB ring. The ceiling is 25 MHz. UHF uses an odd
harmonic. Both paths drain queued samples on normal shutdown and report
producer underruns. See CONTINUOUS.md for RF measurements and limits.

### DVB on Raspberry Pi 5

On Pi 5, DVB transmission requires `/dev/pio0` and `/dev/rpitx-tx0`.
Install matching kernel headers and the acl package. Run
`make -C src/librpitx/tx0 load` as the transmitting user after each boot.
This loads an out-of-tree module and grants that user write access.
After rebuilding the module, stop DVB and unload it with
`sudo rmmod rpitx_tx0` before loading the new build.
Offline phase export with `-S` and BCM transmission work independently of TX0.

### DVB-S2

`dvbs2arm_1v30.s` (2700 lines: mode adaptation, BCH, LDPC, PL framing) was
rewritten in C the same way, and is bit-identical to it over 2000 packets for
both code rates it supported and all three rolloffs.

The C then goes past it. The assembly had QPSK short frames at FEC 1/4 and 3/4
only; the rewrite covers all ten code rates the standard defines for short
frames - 1/4, 1/3, 2/5, 1/2, 3/5, 2/3, 3/4, 4/5, 5/6, 8/9. That is cheap
because the BCH is t=12 at every one of them and the frame is always 16200
bits. The PLHEADER for each rate is checked against GNU Radio.

```sh
sudo ./dvbrf -m dvbs2 -c 3/4 -i stream.ts -f 434e6 -s 250000 -l
```

`-r` takes `0.35`, `0.25` or `0.20`; it and `-c` used to be ignored for
DVB-S2, which always transmitted 3/4 at 0.35 whatever was asked for. An
unsupported code rate is now an error rather than a silent substitution.

The `src/dvb/dvbs2_oracle_test.sh` script
diffs it against the original assembly, which still runs natively because the
Cortex-A76 executes AArch32 at EL0, and `dvbs2_enc_test.c` checks the output
against rules taken from the standard - BCH syndromes in GF(2^14), the LDPC
parity-check equations, both scrambling sequences, the PLHEADER decoded back
into a MODCOD - and finally takes the phases `dvbrf` would transmit and
decodes them back into the transport stream, at every code rate. See
`src/dvb/DVBS2_PORT_NOTES.md`.

`dvbrf -S` writes one byte per QPSK phase index to standard output with
GPIO disabled. For an odd harmonic n, the phase index is multiplied by n
modulo 4 before serialization so the selected harmonic carries the intended
phase. Run `make -C src check-dvb-rx` with FFmpeg, NumPy, GNU Radio DTV and
a DVB-S2 capable leandvb on PATH to check the baseband stream.

Anything still using the BCM2835 DMA path now stops with a clear message
instead of writing into unrelated RP1 registers.

## Carrier frequency on the Pi 5: two bands, two pins

`tune` picks the synthesiser from the frequency you ask for, and **the
output pin changes with it**:

| Frequency | Synthesised by | Output pin |
|---|---|---|
| exact divide of 200 MHz below 100 MHz (50, 25, 10 MHz ...) | GP0 divider off `pll_sys` | **GPIO4** (header pin 7) |
| 100 MHz and everything else, up to 1.6 GHz | `pll_video` PLL -> GP2 | **GPIO6** (header pin 31) |

GP0 is a clock *divider*, not a PLL: asking it for a non-integer ratio
makes it dither between two divisors and the output becomes a comb of
spurs instead of a carrier (200/1.3333 for 150 MHz was a bad case). So
GP0 is only used for exact `pll_sys` divides below 100 MHz; 100 MHz and
above always goes to `pll_video`, which is a real PLL and can be followed
by a large integer divider.

The high band works the way the BCM2835 port does: a fractional-N PLL is
retuned to the carrier. RP1's `pll_video` is idle unless a DPI/DSI panel
is attached, so rpitx borrows it and hands it back on exit. Its 24-bit
feedback fraction gives ~1-3 Hz resolution anywhere in the band (the
BCM2835 has 20 bits). The VCO limit in the driver is 1.6 GHz. For
modulation, the planner prefers a divider that can sustain offsets up to
±125 kHz without changing the integer feedback divider. FC3 measures
the PLL output after post-division using the same crystal as the PLL.
Absolute frequency accuracy needs an external reference.

### Spectral purity: prefer an integer-N frequency

When the VCO can be an exact multiple of the 50 MHz crystal *and* an
exact integer multiple of your carrier, the PLL runs integer-N with its
delta-sigma modulator off and the carrier is clean. Otherwise it runs
fractional-N and you will see DSM spurs either side of the carrier.
`tune` says which one it picked:

```
(fbdiv 30+0/2^24, integer-N: no DSM spurs)         <- clean
(fbdiv 26+671089/2^24, fractional-N: expect ...)   <- spurs
```

Integer-N needs `carrier x R = 50 MHz x n` for some integer `R` that
factors into the dividers. Useful clean spots: 145, 150, 200, 250, 300,
400, 425, 433.333333, 450, 500, 1500 MHz. 434.000 MHz cannot be
integer-N from a 50 MHz reference, so it will always have spurs - when
that happens rpitx prints the nearest frequency that can be done
integer-N.

### Frequency accuracy (`-p`)

`-p <ppm>` now works on the Pi 5 and corrects the RP1 crystal in both
bands. It is off unless you pass it: rpitx also reads an NTP-derived ppm,
but on the Pi 5 that disciplines the *system* clock (a BCM2712
oscillator) and says nothing about RP1's 50 MHz crystal, so it is not
applied to the synthesiser.

Calibrate against a signal of known frequency, not against an
uncalibrated RTL-SDR - a dongle without a TCXO is routinely 50-100 ppm
off, which looks like 30-100 kHz of "error" at UHF.

The clock backend checks for active users of `pll_video` before taking
control. Modulated PLL output stays on GPIO6. Normal shutdown restores
the saved clock state. SIGKILL prevents cleanup. `tune -e` deliberately
leaves the carrier enabled. `tune -s` disconnects matching RP1 clock
outputs on GPIO4 and GPIO6 and leaves the shared PLL alone.

Above 20 MHz the FM, AM and IQ sample senders use `pll_video`.
`piofm` is limited to 20 MHz. `pio_fsk` alternates 10 and 20 kHz.
DVB uses a separate phase sender on GPIO4.

## Frequency constraints of the PIO backends

Below 1 MHz, `rp1::PioTiming` uses `P = round(PIO_CLK/(2f)) - 4`.
Each sample needs room for the instruction overhead and one half-period.
From 1 through 20 MHz the serial sender accumulates phase for each bit.
Instantaneous frequency including deviation must stay positive and within
20 MHz. A retune across the 1 or 20 MHz boundary changes the sender.

## Examples

```sh
# VFO: 10 MHz carrier (low band, wire on GPIO4)
sudo ./tune -f 10000000

# VFO: 434 MHz carrier (high band, wire on GPIO6)
sudo ./tune -f 434000000

# FM tone: 20 kHz carrier, +/-5 kHz deviation, 1 kHz tone, 2 s
sudo ./piofm -f 20000 -d 5000 -r 8000 -t 1000 -n 2

# rpitx FM from an RF-format samplerf file (frequency deviation samples)
sudo ./rpitx -i file.samplerf -m RF -f 20000 -s 8000

# rpitx AM from an RF-format samplerf file (amplitude samples)
sudo ./rpitx -i file.samplerf -m RFA -f 100000 -s 8000
```

Wire: GPIO4 (pin 7 of the 40-pin header) with a short wire antenna; for
SDR testing add an attenuator before the receiver input. The PIO square
wave has strong odd harmonics, so a 10 MHz carrier is receivable at
50/70/90 MHz - `pi5_sdr_test.sh` automates this.

# How to use it
![easymenu](/doc/easymenu.png)
## Easytest
**easytest** is the easiest way to start and see some demonstration. All transmission are made on free ISM band (434MHZ).
To launch it, go to rpitx folder and launch easytest.sh :
```sh
cd rpitx
./easytest.sh
```
Choose your choice with arrows and enter to start it.**Don't forget, some test are made in loop, you have to press CTRL^C to exit and back to menu.**

Easy way to monitor what you are doing is by using a SDR software and a SDR receiver like a rtl-sdr one and set the frequency to 434MHZ.

### Carrier ### 
![Carrier](/doc/Tunerpitx.png)
A simple carrier generated at 434MHZ. 

### Chirp ### 
![Chirp](/doc/chirprpitx.png)
A carrier which move around 434MHZ.

### Spectrum ###
![Spectrum](/doc/spectrumrpitx.png)
A picture is displayed on the waterfall on your SDR. Note that you should make some tweaks in order to obtain contrast and correct size depending on your reception and SDR software you use.

### RfMyFace ###
![Rfmyface](/doc/rfmyface.png)
Spectrum painting of your face using the raspicam for fun !

### FM with RDS ###
![FMRDS](/doc/fmrds.png)
Broadcast FM with RDS. You should receive it with your SDR. This is the modulation that you should hear on your classical FM Radio receiver, but at this time, the frequency is too high.

### Single Side Band modulation (SSB) ###

`./pissb input.wav output.wav` writes stereo float32 IQ at 48 kHz.
Use `-L` for the lower sideband or `-S` for raw float32 IQ on stdout.
`./testssb.sh -S input.wav`, `./testam.sh -S input.wav` and
`./testnfm.sh -S input.wav` use SoX to convert the input to 48 kHz and
write IQFLOAT, RFA and RF data respectively with no GPIO access.
`piam -e` maps audio to a unipolar envelope and `pifm -n` uses a 7 kHz
peak deviation at full scale.

![SSB](/doc/ssbrpitx.png)
This is the classical Hamradio analog voice modulation. Use your SDR in USB mode.

### Slow Scan Television (SSTV) ###
![SSTV](/doc/sstvrpitx.JPG)
This is a picture transmission mode using audio modulation (USB mode). You need an extra software to decode and display it (qsstv,msstv...). This demo uses the Martin1 mode of sstv.


### Pocsag (pager mode) ###
![pocsag](/doc/pocsagrpitx.JPG)
This is a mode used by pagers. You need an extra software to decode. Set your SDR in NBFM mode.

### Freedv (digital voice) ###
![freedv](/doc/freedvrpitx.JPG)
This is state of the art opensource digital modulation. You need Freedv for demodulation.

### Opera (Beacon) ###
![opera](/doc/operarpitx.JPG)
This a beacon mode which sound like Morse. You need opera in mode 0.5 to decode.

## Rpitx and low cost RTL-SDR dongle ##
![rtlmenu](/doc/rlsdrmenu.png)

**rtlmenu** allows to use rtl-sdr receiver dongle and **rpitx** together. This combine receiver and transmission for experimenting. 
To launch it, go to rpitx folder and launch rtlmenu.sh :
```sh
./rtlmenu.sh
```
You have first to set receiver frequency and gain of rtl-sdr. Warning about gain, you should ensure that you have enough gain to receive the signal but not to strong which could saturate it and will not be usefull by **rpitx**.

Choose your choice with arrows and enter to start it.**Don't forget, some test are made in loop, you have to press CTRL^C to exit and back to menu.**


### Record and play ###
![replay](/doc/replay.png)

A typical application, is to replay a signal. Picture above shows a replay of a signal from a RF remote switch.
So first, record few seconds of signal, CTRL^C for stop recording. Then replay it with play.

### Transponder ###
![fmtransponder](/doc/fmtransponder.png)
We can also live transmitting a received band frequency. Here the input frequency is a FM broadcast station which is retransmit on 434MHZ.

### Relay with transmodulation ###
We assume that input frequency is tuned on FM station. It is demodulated and modulate to SSB on 434MHZ. SSB is not HiFi, so prefere to choose a talk radio, music sounds like bit weird !


## Credits and licensing

Original rpitx by Evariste Courjaud, F5OEO. Raspberry Pi 5 port maintained
by specture724. See the [GNU GPL v3](LICENCE), the notices in individual
source files and the licenses of the linked dependencies.
