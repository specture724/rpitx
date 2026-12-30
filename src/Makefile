TOOLS := ../dvbrf ../pisstv ../piopera ../pifsq ../pichirp ../sendiq ../tune ../freedv ../pocsag ../spectrumpaint ../pifmrds ../rpitx ../corel8 ../pift8 ../sendook ../morse ../foxhunt ../pirtty
all: $(TOOLS) ../pissb

CFLAGS	?= -Wall -g -O2 -Wno-unused-variable
CXXFLAGS ?= -std=c++11 -Wall -g -O2 -Wno-unused-variable
LDFLAGS ?= -L/opt/vc/lib
LIBRPITX := librpitx/src/librpitx.a
LDFLAGS += $(LIBRPITX) -lm -lrt -lpthread
# 头文件与静态库始终来自同一个子模块。
CXXFLAGS += -I../.phase2/include
.PHONY: check-library
$(LIBRPITX): check-library
	$(MAKE) -C librpitx/src librpitx.a
	mkdir -p ../.phase2/include
	ln -sfnT ../../src/librpitx/src ../.phase2/include/librpitx
$(TOOLS): $(LIBRPITX) finish_sender.h
.PHONY: check check-arm
check: all ../piam ../pifm ../pidcf77
	$(CC) -O2 -Wall dvb/dvbs_enc_test.c dvb/dvbs_enc.c -o ../.phase2/check-dvbs
	../.phase2/check-dvbs
	$(CC) -O2 -Wall dvb/dvbs2_enc_test.c dvb/dvbs2_enc.c -o ../.phase2/check-dvbs2
	../.phase2/check-dvbs2
	$(CXX) $(CXXFLAGS) librpitx/tests/rp1plan.cpp $(LDFLAGS) -o ../.phase2/check-rp1
	../.phase2/check-rp1
	python3 check_offline.py

.PHONY: check-pio check-ft8 check-pocsag check-morse check-tones
check-morse: ../morse
	python3 morse/check_morse.py ../morse

.PHONY: check-ook check-freedv check-codes
check-codes: ../corel8 ../piopera
	python3 check_codes.py ../corel8 ../piopera

check-ook: ../sendook
	python3 ook/check_ook.py ../sendook

check-freedv: ../freedv
	$(CXX) -std=c++11 -O2 -Wall freedv/check_freedv.cpp -lcodec2 -o ../.phase2/check-freedv
	../freedv -S resources/SAMPLE_FREEDV.rf 145000000 400 > ../.phase2/freedv.f32
	../.phase2/check-freedv < ../.phase2/freedv.f32

check-tones: ../pisstv ../pirtty ../pichirp ../foxhunt
	cd .. && python3 src/check_tones.py

.PHONY: check-fsq
check-fsq: ../pifsq
	test -n "$(FLDIGI_SRC)"
	$(CXX) -std=c++11 -I$(FLDIGI_SRC)/include -I$(FLDIGI_SRC)/fsq fsq/check_fsq.cpp -o ../.phase2/fsq-ref
	cd .. && python3 src/fsq/check_fsq.py

check-pocsag: ../pocsag
	python3 pocsag/check_pocsag.py ../pocsag

check-ft8: ../pift8
	python3 pift8/check_ft8.py ../pift8

check-pio: $(LIBRPITX)
	$(MAKE) -C librpitx/src internal-pio INTERNAL_OBJ="$(abspath ../.phase2/internal.o)"
	$(CXX) $(CXXFLAGS) librpitx/tests/internal.cpp ../.phase2/internal.o $(LDFLAGS) -o ../.phase2/check-pio
	timeout -k 1 8 ../.phase2/check-pio

.PHONY: check-streams
check-streams: check-pio ../dvbrf ../piam ../pifm ../pissb
	$(CXX) $(CXXFLAGS) dvb/dvbrf.cpp dvb/dvbs_enc.o dvb/dvbs2_enc.o dvb/fec100.o ../.phase2/internal.o $(LDFLAGS) -o ../.phase2/dvb-int
	$(CXX) $(CXXFLAGS) sendiq.cpp ../.phase2/internal.o $(LDFLAGS) -lsamplerate -o ../.phase2/iq-int
	$(CXX) $(CXXFLAGS) rpitxv1/rpitx.cpp ../.phase2/internal.o $(LDFLAGS) -o ../.phase2/rpitx-int
	python3 check_streams.py $(IQ_INPUT)

.PHONY: check-iq check-control
check-iq: ../sendiq ../rpitx ../pissb ../piam ../pifm
	cd .. && python3 src/check_iq.py $(abspath $(IQ_INPUT))
	python3 rpitxv1/check_samples.py ../rpitx

check-control: check-pio ../pissb
	$(CXX) $(CXXFLAGS) -DRP1_INTERNAL_TEST sendiq.cpp librpitx/src/gpio.cpp ../.phase2/internal.o $(LDFLAGS) -lsamplerate -o ../.phase2/iq-control
	cd .. && python3 src/check_control.py

.PHONY: check-dvb-rx
check-dvb-rx: ../dvbrf
	cd .. && python3 -B src/dvb/check_receive.py

check-arm:
	sh dvb/dvbs2_oracle_test.sh
CXX ?= c++
CC ?= cc
INSTALL_DIR ?= /usr/local/bin

../pissb: ssbgen/test_ssb.c ssbgen/ssb_gen.c ssbgen/ssb_gen.h
	$(CC) $(CFLAGS) -o $@ ssbgen/test_ssb.c ssbgen/ssb_gen.c -lsndfile -lm

.PHONY: check-ssb
check-ssb: ../pissb
	cd .. && python3 src/ssbgen/check_ssb.py

../pisstv : sstv/pisstv.cpp fm_tones.h
	$(CXX) $(CXXFLAGS) -o ../pisstv sstv/pisstv.cpp  $(LDFLAGS)
	
../foxhunt : foxhunt/foxhunt.cpp fm_tones.h
	$(CXX) $(CXXFLAGS) -o ../foxhunt foxhunt/foxhunt.cpp  $(LDFLAGS)
	
	
../pirtty : pirtty/pirtty.cpp fm_tones.h
	$(CXX) $(CXXFLAGS) -o ../pirtty pirtty/pirtty.cpp  $(LDFLAGS)

../piopera : opera/opera.cpp 
	$(CXX) $(CXXFLAGS) -o ../piopera opera/opera.cpp  $(LDFLAGS)

../pifsq : fsq/pifsq.cpp fm_tones.h
	$(CXX) $(CXXFLAGS) -o ../pifsq fsq/pifsq.cpp  $(LDFLAGS)

../pichirp : chirp/chirp.cpp fm_tones.h
	$(CXX) $(CXXFLAGS) -o ../pichirp chirp/chirp.cpp $(LDFLAGS) 

../morse : morse/morse.cpp 
	$(CXX) $(CXXFLAGS) -o ../morse morse/morse.cpp  $(LDFLAGS)

../piofm ../pio_fsk: ../%: piofm/%.c piofm/output.cpp piofm/output.h $(LIBRPITX)
	$(CC) $(CFLAGS) -c $< -o piofm/$*.o
	$(CXX) $(CXXFLAGS) -o $@ piofm/$*.o piofm/output.cpp $(LDFLAGS)

../sendiq : sendiq.cpp 
	$(CXX) $(CXXFLAGS) -o ../sendiq sendiq.cpp $(LDFLAGS) -lsamplerate

../tune : tune.cpp 
	$(CXX) $(CXXFLAGS) -o ../tune tune.cpp  $(LDFLAGS)

../freedv : freedv/freedv.cpp fm_tones.h
	$(CXX) $(CXXFLAGS) -o ../freedv freedv/freedv.cpp  $(LDFLAGS)

# Both DVB encoders were written as 32-bit ARM assembly, which does not build
# on a 64-bit Pi. dvbs_enc.c replaces dvbsenco8.s and dvbs2_enc.c replaces
# dvbs2arm_1v30.s, both in portable C and both verified bit-identical against
# the assembly they replace, so DVB-S and DVB-S2 now build everywhere. The
# assembly is kept in the tree as the reference the C was derived from.
../dvbrf : dvb/dvbrf.cpp dvb/dvbs_enc.c dvb/dvbs2_enc.c dvb/dvbs2_tables.h dvb/fec100.c dvb/fec100.h
	$(CC) $(CFLAGS) -c -o dvb/dvbs_enc.o dvb/dvbs_enc.c
	$(CC) $(CFLAGS) -c -o dvb/dvbs2_enc.o dvb/dvbs2_enc.c
	$(CC) $(CFLAGS) -c -o dvb/fec100.o dvb/fec100.c
	$(CXX) $(CXXFLAGS) -o ../dvbrf dvb/dvbrf.cpp dvb/dvbs_enc.o dvb/dvbs2_enc.o dvb/fec100.o $(LDFLAGS)

../pocsag: pocsag/pocsag.cpp 
	$(CXX) $(CXXFLAGS) -o ../pocsag pocsag/pocsag.cpp $(LDFLAGS)

../spectrumpaint: spectrumpaint/spectrum.cpp 
	$(CXX) $(CXXFLAGS) -o ../spectrumpaint spectrumpaint/spectrum.cpp $(LDFLAGS)

.PHONY: check-rds
check-rds: ../pifmrds
	$(CC) $(CFLAGS) -fPIC -shared pifmrds/control_pipe.c pifmrds/rds.c pifmrds/waveforms.c -o ../.phase2/check-control.so -lm
	cd .. && python3 src/pifmrds/check_rds.py

../pifmrds: pifmrds/rds.c pifmrds/waveforms.c pifmrds/pi_fm_rds.cpp pifmrds/fm_mpx.c pifmrds/control_pipe.c pifmrds/rds_wav.c
	$(CC) $(CFLAGS) -c -o pifmrds/rds.o pifmrds/rds.c
	$(CC) $(CFLAGS) -c -o pifmrds/control_pipe.o pifmrds/control_pipe.c
	$(CC) $(CFLAGS) -c -o pifmrds/waveforms.o pifmrds/waveforms.c
	$(CC) $(CFLAGS) -c -o pifmrds/rds_wav.o pifmrds/rds_wav.c
	$(CC) $(CFLAGS) -c -o pifmrds/fm_mpx.o pifmrds/fm_mpx.c
	$(CC) -o pifmrds/rds_wav pifmrds/rds_wav.o pifmrds/rds.o pifmrds/waveforms.o pifmrds/fm_mpx.o -lm -lsndfile
	$(CXX) $(CXXFLAGS) -Wno-write-strings -o ../pifmrds pifmrds/rds.o pifmrds/waveforms.o pifmrds/pi_fm_rds.cpp pifmrds/fm_mpx.o pifmrds/control_pipe.o -lsndfile $(LDFLAGS)

../rpitx: rpitxv1/rpitx.cpp samplerf.h
	$(CXX) $(CXXFLAGS) -Wno-write-strings -o ../rpitx rpitxv1/rpitx.cpp $(LDFLAGS)

../corel8: corel8/corel8.cpp corel8/costas8.h 
	$(CXX) $(CXXFLAGS) -Wno-write-strings -o ../corel8 corel8/corel8.cpp $(LDFLAGS)

FT8_SOURCES := $(addprefix pift8/ft8_lib/ft8/,constants.cpp encode.cpp pack.cpp text.cpp)
../pift8 : pift8/pift8.cpp $(FT8_SOURCES) $(wildcard pift8/ft8_lib/ft8/*.h)
	$(CXX) $(CXXFLAGS) -Wno-write-strings -o ../pift8 pift8/pift8.cpp $(FT8_SOURCES) $(LDFLAGS)

../sendook: ook/sendook.cpp ook/optparse.c ook/optparse.h
	$(CXX) $(CXXFLAGS) -Wno-write-strings -o ../sendook ook/sendook.cpp ook/optparse.c $(LDFLAGS)

CFLAGS_Pifm	= -Wall -g -O2 -Wno-unused-variable
LDFLAGS_Pifm	= -lsndfile
../pifm : fm/pifm.c audio_rf.h samplerf.h
	$(CC) $(CFLAGS_Pifm) -o ../pifm fm/pifm.c  $(LDFLAGS_Pifm)

CFLAGS_Piam	= -Wall -g -O2 -Wno-unused-variable
LDFLAGS_Piam	= $(LDFLAGS_Pifm)
../piam : am/piam.c audio_rf.h samplerf.h
	$(CC) $(CFLAGS_Piam) -o ../piam am/piam.c  $(LDFLAGS_Piam)

CFLAGS_Pidcf77	= -Wall -g -O2 -Wno-unused-variable
../pidcf77 : dcf77/pidcf77.c samplerf.h
	$(CC) $(CFLAGS_Pidcf77) -o ../pidcf77 dcf77/pidcf77.c
clean:
	rm -f $(TOOLS) ../pissb ../pifm ../piam ../pidcf77 ../piofm ../pio_fsk

install: all ../piam ../pifm ../pidcf77
	install -m 0755 ../pissb $(INSTALL_DIR)
	install -m 0755 ../pifm $(INSTALL_DIR)
	install -m 0755 ../corel8 $(INSTALL_DIR)
	install -m 0755 ../dvbrf $(INSTALL_DIR)
	install -m 0755 ../pisstv $(INSTALL_DIR)
	install -m 0755 ../foxhunt $(INSTALL_DIR)
	install -m 0755 ../pirtty $(INSTALL_DIR)
	install -m 0755 ../piopera $(INSTALL_DIR)
	install -m 0755 ../pifsq $(INSTALL_DIR)
	install -m 0755 ../pichirp $(INSTALL_DIR)
	install -m 0755 ../sendiq $(INSTALL_DIR)
	install -m 0755 ../tune $(INSTALL_DIR)
	install -m 0755 ../freedv $(INSTALL_DIR)
	install -m 0755 ../rpitx $(INSTALL_DIR)
	install -m 0755 ../pift8 $(INSTALL_DIR)
	install -m 0755 ../sendook $(INSTALL_DIR)
	install -m 0755 ../pifmrds $(INSTALL_DIR)
	install -m 0755 ../pocsag $(INSTALL_DIR)
	install -m 0755 ../piam $(INSTALL_DIR)
	install -m 0755 ../pidcf77 $(INSTALL_DIR)
	install -m 0755 ../spectrumpaint $(INSTALL_DIR)
	install -m 0755 ../morse $(INSTALL_DIR)
