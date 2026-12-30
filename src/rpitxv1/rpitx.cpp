/*<rpitx is a software which use the GPIO of Raspberry Pi to transmit HF>
    This version is to allow back compatibility with rpitx v1
    Copyright (C) 2015-2018  Evariste COURJAUD F5OEO (evaristec@gmail.com)
    Transmitting on HF band is surely not permitted without license (Hamradio for example).
    Usage of this software is not the responsability of the author.
	
    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 2 of the License, or
    (at your option) any later version.
    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.
    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
   
   Thanks to first test of RF with Pifm by Oliver Mattos and Oskar Weigl 	
   INSPIRED BY THE IMPLEMENTATION OF PIFMDMA by Richard Hirst <richardghirst@gmail.com>  December 2012
   Helped by a code fragment by PE1NNZ (http://pe1nnz.nl.eu.org/2013/05/direct-ssb-generation-on-pll.html)
 */
#include <unistd.h>
#include <librpitx/librpitx.h>
#include <stdio.h>
#include <stdarg.h>     /* va_list, va_start, va_arg, va_end */
#include <cstring>
#include <signal.h>
#include <stdlib.h>
#include <cmath>
#include <climits>
#include <cerrno>
#include <cfloat>
#include <sys/stat.h>


#define PROGRAM_VERSION "2.0"

static volatile sig_atomic_t running=1;
#include "../samplerf.h"
#include "../finish_sender.h"
static_assert(sizeof(samplerf_t) == 16, "samplerf size");
static_assert(sizeof(float) == 4 && sizeof(std::complex<float>) == 8, "float32 IQ");

void print_usage(void)
{
fprintf(stderr,"Warning : rpitx V2 is only to try to be compatible with version 1\n");

fprintf(stderr,\
"\nrpitx -%s\n\
Usage:\nrpitx [-i File Input][-m ModeInput] [-f frequency output] [-s Samplerate] [-l | -S] [-p ppm] [-q harmonic] [-h] \n\
-m            IQ (raw int16 I/Q), IQFLOAT (raw float32 I/Q)\n\
              RF/RFA (16 bytes: float64 deviation in Hz or amplitude, 8 reserved bytes)\n\
	      {VFO (constant frequency)}\n\
-i            path to File Input \n\
-f float      carrier frequency in Hz\n\
-l            loop mode for file input\n\
-S            export raw float32 samples to stdout without hardware (IQ pairs or RF/RFA values, no VFO)\n\
-p float      frequency correction in parts per million (ppm), positive or negative, for calibration, default 0.\n\
-q            Use harmonic number n\n\
-h            help (this help).\n\
-s            input sample rate in Hz\n\
\n",\
PROGRAM_VERSION);

} /* end function print_usage */

static void
terminate(int)
{
    running=false;
   
}

static void fatal(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	exit(EXIT_FAILURE);
}

static int positive_integer(const char *value, const char *name)
{
    char *end;
    errno = 0;
    long number = strtol(value, &end, 10);
    if (errno || end == value || *end || number <= 0 || number > INT_MAX)
        fatal("Invalid %s: %s\n", name, value);
    return static_cast<int>(number);
}

int main(int argc, char* argv[])
{
    enum {MODE_RPITX_IQ=0,MODE_RPITX_RF,MODE_RPITX_RFA,MODE_RPITX_IQ_FLOAT,MODE_RPITX_VFO};
	int a;
	int anyargs = 0;
	int Mode = MODE_RPITX_IQ;
	int SampleRate=48000;
	double SetFrequency=1e6;//1MHZ
	float ppmpll=0.0;
    bool export_samples=false;
    char *FileName=NULL;
    FILE *FileInHandle=NULL;
    bool loop_mode_flag=false;
    bool useStdin=false;
    int Harmonic=1;
  char * endptr;
	while(1)
	{
		a = getopt(argc, argv, "Si:f:m:s:p:q:hld:w:c:ra:");
	
		if(a == -1) 
		{
			if(anyargs) break;
			else a='h'; //print usage and exit
		}
		anyargs = 1;	

		switch(a)
		{
		case 'i': // File name
			FileName = optarg;
			break;
		case 'f': // Frequency
			errno = 0;
			SetFrequency = strtod(optarg, &endptr);
			if (errno || endptr == optarg || *endptr || !std::isfinite(SetFrequency) ||
			    SetFrequency < 1 || SetFrequency > 1.6e9)
				fatal("Invalid frequency: %s\n", optarg);
			break;
		case 'm': // Mode (IQ,IQFLOAT,RF,RFA)
			Mode = -1;
			if(strcmp("IQ",optarg)==0) Mode=MODE_RPITX_IQ;
			if(strcmp("RF",optarg)==0) Mode=MODE_RPITX_RF;	
			if(strcmp("RFA",optarg)==0) Mode=MODE_RPITX_RFA;
			if(strcmp("IQFLOAT",optarg)==0) Mode=MODE_RPITX_IQ_FLOAT;
			if(strcmp("VFO",optarg)==0) Mode=MODE_RPITX_VFO;
			if (Mode < 0) fatal("Invalid mode: %s\n", optarg);
			break;
		case 'S':
			export_samples = true;
			break;
		case 's':
			SampleRate = positive_integer(optarg, "sample rate");
			break;
		case 'p':  //	ppmcorrection
			errno = 0;
			ppmpll = strtof(optarg, &endptr);
			if (errno || endptr == optarg || *endptr || !(std::fabs(ppmpll) <= 500000))
				fatal("Invalid ppm: %s\n", optarg);
			break;
		case 'h': // help
			print_usage();
			exit(1);
			break;
		case 'l': // loop mode
			loop_mode_flag = true;
			break;
		case 'd': // Dma Sample Burst
			fprintf(stderr,"Warning : 'd' parameter not used in this version\n");
			break;
		case 'c': fprintf(stderr,"Warning : 'c' parameter not used in this version\n");
			break;
		case 'w': // No use pwmfrequency 
				fprintf(stderr,"Warning : 'w' parameter not used in this version\n");
			break;
		case 'r': // Randomize PWM frequency 
				fprintf(stderr,"Warning : 'r' parameter not used in this version\n");			
			break;
		case 'a': // DMA Channel 1-14
			 	fprintf(stderr,"Warning : 'a' parameter not used in this version\n");
			break;
		case 'q': // Harmonic number
			Harmonic = positive_integer(optarg, "harmonic");
			break;
        	case -1:
        	break;

		case '?':
			if (isprint(optopt) )
 			{
 				fprintf(stderr, "rpitx: unknown option `-%c'.\n", optopt);
 			}
			else
			{
				fprintf(stderr, "rpitx: unknown option character `\\x%x'.\n", optopt);
			}
			print_usage();

			exit(1);
			break;			
		default:
			print_usage();
			exit(1);
			break;
		}/* end switch a */
	}/* end while getopt() */

	if (optind != argc) fatal("Unexpected argument: %s\n", argv[optind]);
	if (export_samples && (Mode == MODE_RPITX_VFO || loop_mode_flag))
		fatal("-S cannot be used with VFO or -l\n");
	const size_t stride = Mode == MODE_RPITX_IQ ? 4 : Mode == MODE_RPITX_IQ_FLOAT ? 8 : sizeof(samplerf_t);
	if((Mode==MODE_RPITX_IQ)||(Mode==MODE_RPITX_IQ_FLOAT)||(Mode==MODE_RPITX_RF)||(Mode==MODE_RPITX_RFA))
	{
		if (!FileName) fatal("Missing input file (-i)\n");
		if(strcmp(FileName,"-")==0)
		{
			FileInHandle = stdin;
			useStdin = true;
		}
		else FileInHandle = fopen(FileName	,"rb");
		if (FileInHandle ==NULL)
		{
			fatal("Failed to read Filein %s\n",FileName);
		}
		struct stat st;
		if (fstat(fileno(FileInHandle), &st)) fatal("Cannot inspect input\n");
		if (loop_mode_flag && (useStdin || !S_ISREG(st.st_mode)))
			fatal("Loop mode requires a regular file\n");
		if (S_ISREG(st.st_mode) && (!st.st_size || st.st_size % stride))
			fatal("Empty or incomplete input record\n");
	}

    for (int i : {SIGINT, SIGTERM, SIGHUP, SIGPIPE}) {
        struct sigaction sa;

        std::memset(&sa, 0, sizeof(sa));
        sa.sa_handler = terminate;
        sigaction(i, &sa, NULL);
    }

    if (Mode == MODE_RPITX_VFO) {
        clkgpio clk;
        clk.SetAdvancedPllMode(true);
        if (ppmpll) clk.Setppm(ppmpll);
        if (clk.SetCenterFrequency(SetFrequency, 10) < 0) return 1;
        if (!clk.pi_is_rp1 && clk.SetFrequency(0) < 0) return 1;
        clk.enableclk(4);
        while (running) sleep(1);
        clk.disableclk(4);
        return 0;
    }
    int result = 0;
    // For IQ
    #define IQBURST 4000
    iqbasesender *iqsender=NULL;
    std::complex<float> CIQBuffer[IQBURST];	
    // For RF (FM)
    //For RFA (AM)
    ambasesender *amsender=NULL;
    fmbasesender *fmsender=NULL;
    float AmOrFmBuffer[IQBURST];	
    int FifoSize=IQBURST*4;
    //Init
    if (!export_samples) switch(Mode)
    {
            case MODE_RPITX_IQ:
            case MODE_RPITX_IQ_FLOAT:
            {
                iqsender=NewIqSender(SetFrequency,SampleRate,14,FifoSize,MODE_IQ);
                iqsender->Setppm(ppmpll);  
            }
            break;
            case MODE_RPITX_RFA://Amplitude
            {
                amsender=NewAmSender(SetFrequency,SampleRate,14,FifoSize);
                if (ppmpll) amsender->Setppm(ppmpll);
            }
            break;
            case MODE_RPITX_RF://Frequency
            {
                fmsender=NewFmSender(SetFrequency,SampleRate,14,FifoSize);
                if (ppmpll) fmsender->Setppm(ppmpll);
            }

    }        

    static unsigned char input[IQBURST * sizeof(samplerf_t)];
    const bool iq = Mode == MODE_RPITX_IQ || Mode == MODE_RPITX_IQ_FLOAT;
    bool have_samples = false;
    while(running && (!iqsender || iqsender->ok()) &&
          (!amsender || amsender->ok()) && (!fmsender || fmsender->ok()))
    {
        // 按字节读取，才能发现管道末尾不足一条记录的数据。
        size_t bytes = fread(input, 1, IQBURST * stride, FileInHandle);
        if (ferror(FileInHandle)) {
            if (!running && errno == EINTR) break;
            perror("rpitx input");
            result = 1;
            break;
        }
        if (bytes % stride || (!bytes && !have_samples)) {
            fprintf(stderr, "Empty or incomplete input record\n");
            result = 1;
            break;
        }
        if (!bytes) {
            if (!feof(FileInHandle)) {
                fprintf(stderr, "Input stopped before EOF\n");
                result = 1;
                break;
            }
            if (!loop_mode_flag) break;
            if (fseek(FileInHandle, 0, SEEK_SET) != 0) {
                perror("rpitx rewind");
                result = 1;
                break;
            }
            have_samples = false;
            continue;
        }
        have_samples = true;
        const size_t count = bytes / stride;
        for (size_t i = 0; i < count; ++i) {
            const unsigned char *record = input + i * stride;
            if (Mode == MODE_RPITX_IQ) {
                int16_t pair[2];
                memcpy(pair, record, sizeof(pair));
                CIQBuffer[i] = {pair[0] / 32768.0f, pair[1] / 32768.0f};
            } else if (Mode == MODE_RPITX_IQ_FLOAT) {
                float pair[2];
                memcpy(pair, record, sizeof(pair));
                if (!std::isfinite(pair[0]) || !std::isfinite(pair[1])) {
                    result = 1;
                    break;
                }
                CIQBuffer[i] = {pair[0], pair[1]};
            } else {
                samplerf_t sample;
                memcpy(&sample, record, sizeof(sample));
                if (!std::isfinite(sample.Frequency) || std::fabs(sample.Frequency) > FLT_MAX) {
                    result = 1;
                    break;
                }
                AmOrFmBuffer[i] = static_cast<float>(sample.Frequency);
            }
        }
        if (result) {
            fprintf(stderr, "Sample outside finite float32 range\n");
            break;
        }
        if (export_samples) {
            size_t written = iq ? fwrite(CIQBuffer, sizeof(CIQBuffer[0]), count, stdout)
                                : fwrite(AmOrFmBuffer, sizeof(float), count, stdout);
            if (written != count || ferror(stdout)) {
                perror("rpitx output");
                result = 1;
                break;
            }
        } else if (iq) {
            iqsender->SetIQSamples(CIQBuffer, count, Harmonic);
        } else if (Mode == MODE_RPITX_RFA) {
            amsender->SetAmSamples(AmOrFmBuffer, count);
        } else {
            fmsender->SetFrequencySamples(AmOrFmBuffer, count);
        }
    }
    if (export_samples) {
        if (fflush(stdout) != 0) {
            perror("rpitx output");
            result = 1;
        }
    } else switch(Mode)
    {
        case MODE_RPITX_IQ:
        case MODE_RPITX_IQ_FLOAT:result |= finish_sender(iqsender);
        break;
        case MODE_RPITX_RFA:result |= finish_sender(amsender);break;
        case MODE_RPITX_RF:result |= finish_sender(fmsender);break;
    }
    if (!useStdin) fclose(FileInHandle);
    return result;
}
