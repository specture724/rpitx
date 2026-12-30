#include <unistd.h>
#include <librpitx/librpitx.h>
#include <stdio.h>
#include <cstring>
#include <signal.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include <sys/stat.h>
#include <limits.h>
#include <utility>
#include "../finish_sender.h"

// DVBS ENCODER
extern "C" 
{
	#include "fec100.h"
}
extern "C" void 	dvbsenco_init	(void) ;
extern "C" uchar*	dvbsenco	(uchar*) ;	
extern "C" void energy (uchar* input,uchar *output) ;
extern "C" void reed (uchar *input188) ;
extern "C" uchar*	interleave 	(uchar* packetin) ; 

// DVBS2 ENCODER
// dvbs2_enc.c, which keeps the entry points and the calling convention of the
// dvbs2arm_1v30.s assembly it replaces. param1 carries a buffer address, so it
// must be pointer-sized.
extern "C" uint32_t _dvbs2arm_control (uint32_t command, uintptr_t param1) ;
extern "C" uchar* _dvbs2arm_process_packet (uchar *packet188) ;
extern "C" uchar* dvbs2_finish(void);

volatile sig_atomic_t running=1;

#define PROGRAM_VERSION "0.1"

void print_usage(void)
{

fprintf(stderr,\
"\ndvbrf -%s\n\
Usage:\ndvbrf [-i File Input][-s Samplerate][-l] [-f Frequency] [-n Harmonic number] \n\
-i            path to Transport Stream File Input \n\
-S            write phase indices (one byte per symbol) to stdout, no GPIO \n\
-s            SampleRate 1-1000000 (symbols/s) \n\
-m            Mode : {dvbs,dvbs2}, default dvbs \n\
-c            Fec : dvbs {1/2,2/3,3/4,5/6,7/8,carrier} \n\
-c            dvbs2 {1/4,1/3,2/5,1/2,3/5,2/3,3/4,4/5,5/6,8/9} \n\
-r            dvbs2 rolloff : {0.35,0.25,0.20}, default 0.35 \n\
-f float      target frequency in Hz, up to 1600 MHz, subject to backend limits\n\
-l            loop mode for file input\n\
-n            Use harmonic number n\n\
-?            help (this help).\n\
\n\
dvbs2 is QPSK short frames, the ten code rates the standard defines for them.\n\
\n",\
PROGRAM_VERSION);

} /* end function print_usage */

static void
terminate(int)
{
    
	running=false;	
   
}

#define MAX_SAMPLERATE 1000000
#define MAX_FREQUENCY 1e9

int main(int argc, char* argv[])
{
	int a;
	bool symbols = false;
	double SetFrequency=434e6;
	char *end;
	bool manualHarmonic = false;
	int result = 0;
	int SampleRate=48000;
	bool loop_mode_flag=false;
	char* FileName=NULL;
	int Harmonic=1;
	int FEC=-1;
	const char *FecArg=NULL;
	int FecS2=0x34;                 // 0x34 = 3/4, as the encoder numbers them
	int RollOffS2=0x35;             // 0x35, 0x25 or 0x20
	enum {DVBS,DVBS2};
	int DVB_Mode=DVBS;//
	int nbphase=4;
	while(1)
	{
		a = getopt(argc, argv, "Si:f:s:n:lc:m:r:");
	
		if(a == -1) break;

		switch(a)
		{
		case 'S':
			symbols = true;
			break;
		case 'i': // File name
			FileName = optarg;
			break;
		case 'f': // Frequency
			SetFrequency = strtod(optarg, &end);
			if (*end || !(SetFrequency >= 1 && SetFrequency <= 1.6e9)) return 1;
			break;
		case 's': // SampleRate (Only needeed in IQ mode)
			{
				long rate = strtol(optarg, &end, 10);
				if (*end || rate <= 0 || rate > MAX_SAMPLERATE) return 1;
				SampleRate = rate;
			}
			break;
		case 'c': // FEC
			FecArg=optarg;
			FEC=-1;
			if(strcmp("1/2",optarg)==0) FEC=1;
			if(strcmp("2/3",optarg)==0) FEC=2;
			if(strcmp("3/4",optarg)==0) FEC=3;
			if(strcmp("5/6",optarg)==0) FEC=5;
			if(strcmp("7/8",optarg)==0) FEC=7;
			if(strcmp("carrier",optarg)==0) {fprintf(stderr,"Carrier mode\n");FEC=0;}//CARRIER MODE

			break;
		case 'r': // DVB-S2 rolloff
			if(strcmp("0.35",optarg)==0) RollOffS2=0x35;
			else if(strcmp("0.25",optarg)==0) RollOffS2=0x25;
			else if(strcmp("0.20",optarg)==0||strcmp("0.2",optarg)==0) RollOffS2=0x20;
			else {fprintf(stderr,"dvbrf: -r must be 0.35, 0.25 or 0.20\n");exit(1);}
			break;
		case 'm': // Mode
			if(strcmp("dvbs",optarg)==0) DVB_Mode=DVBS;
			else if(strcmp("dvbs2",optarg)==0) DVB_Mode=DVBS2;
			else { fprintf(stderr, "Unknown DVB mode\n"); return 1; }
		break;		
		case 'n': // help
			{
				long h = strtol(optarg, &end, 10);
				if (*end || h < 1 || h > INT_MAX || !(h & 1)) {
					fprintf(stderr, "Expected a positive odd harmonic\n");
					return 1;
				}
				Harmonic = h;
				manualHarmonic = true;
			}
			break;
		case 'l': // loop mode
			loop_mode_flag = true;
			break;
		case -1:
        	break;
		case '?':
			if (isprint(optopt) )
 			{
 				fprintf(stderr, "dvbrf: unknown option `-%c'.\n", optopt);
 			}
			else
			{
				fprintf(stderr, "dvbrf: unknown option character `\\x%x'.\n", optopt);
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

	if(FileName==NULL || optind != argc) {print_usage(); return 1;}
	// The two modes accept different code rates, so -c is checked against the
	// mode rather than against DVB-S alone.
	if(DVB_Mode==DVBS2)
	{
		// The ten code rates DVB-S2 defines for short frames, in MODCOD
		// order. The encoder takes them as 0x34 for 3/4 and so on.
		static const struct { const char *name; int fec; } S2Fecs[]={
			{"1/4",0x14},{"1/3",0x13},{"2/5",0x25},{"1/2",0x12},{"3/5",0x35},
			{"2/3",0x23},{"3/4",0x34},{"4/5",0x45},{"5/6",0x56},{"8/9",0x89}};
		FecS2=0;
		for(unsigned i=0;FecArg!=NULL&&i<sizeof(S2Fecs)/sizeof(S2Fecs[0]);i++)
			if(strcmp(S2Fecs[i].name,FecArg)==0) FecS2=S2Fecs[i].fec;
		if(FecS2==0)
		{
			fprintf(stderr,"dvbrf: -m dvbs2 needs -c one of");
			for(unsigned i=0;i<sizeof(S2Fecs)/sizeof(S2Fecs[0]);i++)
				fprintf(stderr," %s",S2Fecs[i].name);
			fprintf(stderr,"%s%s\n",FecArg?", not ":"",FecArg?FecArg:"");
			exit(1);
		}
	}
	else if(FEC<0)
	{
		fprintf(stderr,"dvbrf: -m dvbs needs -c 1/2, 2/3, 3/4, 5/6, 7/8 "
			"or carrier%s%s\n",FecArg?", not ":"",FecArg?FecArg:"");
		exit(1);
	}
	 for (int i : {SIGINT, SIGTERM, SIGHUP, SIGPIPE}) {
        struct sigaction sa;

        std::memset(&sa, 0, sizeof(sa));
        sa.sa_handler = terminate;
        sigaction(i, &sa, NULL);
    }

	FILE *tsfile=NULL;
	if(strcmp(FileName,"-")==0)
		tsfile=stdin;
	else	
		tsfile=fopen(FileName,"rb");
	if (tsfile==NULL) 
	{	
		fprintf(stderr, "input file issue\n");
		return 1;
	}
	struct stat st;
	if (fstat(fileno(tsfile), &st) || (loop_mode_flag && !S_ISREG(st.st_mode)) ||
	    (S_ISREG(st.st_mode) && (st.st_size == 0 || st.st_size % 188))) {
		fprintf(stderr, "Expected complete 188-byte packets and a seekable file for looping\n");
		return 1;
	}

	// The modulator runs a serialiser at carrier*phases, so the carrier has
	// a hard ceiling and UHF is reached on an odd harmonic. On the RP1 that
	// ceiling is the PIO clock; on the BCM2835 it is the PWM.
	double PhaseCeiling=RpitxPhaseMaxCarrier(nbphase);
	if (!PhaseCeiling) PhaseCeiling = 1e9 / (nbphase * 2);
	if (!manualHarmonic) Harmonic = (int)ceil(SetFrequency / PhaseCeiling) | 1;
	if (SetFrequency / Harmonic > PhaseCeiling || SetFrequency < Harmonic) {
		fprintf(stderr, "Harmonic outside the phase backend range\n");
		return 1;
	}
	if(Harmonic>1)
		fprintf(stderr,"Using harmonic %d : main frequency=%0.f\n",Harmonic,SetFrequency/(float)Harmonic);

	phasebasesender *sender = nullptr;
	auto start = [&](int fifo) {
		if (symbols) return true;
		sender = NewPhaseSender(SetFrequency/Harmonic, SampleRate, nbphase, 14, fifo);
		if (!sender || !sender->ok()) return false;
		padgpio pad;
		pad.setlevel(7);
		return true;
	};
	auto emit = [&](int *phases, int count) {
		if (symbols) {
			for (int i = 0; i < count; ++i)
				if (putchar(phases[i]) == EOF) return false;
			return true;
		}
		sender->SetPhaseSamples(phases, count);
		return sender->ok();
	};
	int MapDVBS[4]={0,3,1,2};
	// 第 n 次谐波的相位为基频相位的 n 倍，奇数 n 在模 4 下的逆元为自身。
	if (Harmonic % 4 == 3) std::swap(MapDVBS[1], MapDVBS[2]);
	if(DVB_Mode==DVBS)
	{
		if (!start(204*100*4)) result = 1;

		#define BURST_PACKET 10
		#define BURST_SIZE 204*BURST_PACKET
		int PhaseBuffer[BURST_SIZE*4*2]; //4 dibit by byte

		static uint32_t BuffAligned[256*2];
		static uchar	*TsBuffer=(uchar *)BuffAligned ;
		static unsigned char BuffIQ[204*2]; //QPSK 2bit per sample : 4 dibits by byte
		static uchar *pRS204=NULL;
		

		dvbsenco_init() ;
		viterbi_init(FEC);
		int padding = 0;
		while(running && !result)
		{
			
						
						int nbread=fread(TsBuffer,sizeof(uchar),BURST_PACKET*188,tsfile);
						if (!nbread && !loop_mode_flag && feof(tsfile) && padding) {
							const uchar null_packet[188] = {0x47, 0x1f, 0xff, 0x10};
							memcpy(TsBuffer, null_packet, sizeof(null_packet));
							nbread = sizeof(null_packet);
							--padding;
						} else if (nbread && FEC) {
							// 交织器最多延迟 11 个包，额外一个空包将卷积编码器余位送出。
							padding = 12;
						}
						
						if(nbread>0)
						{
							if (nbread % 188) { result = 1; break; }
							for(int p=0;p<nbread/188 && running;p++)
							{	
								if (TsBuffer[p*188] != 0x47) {
									fprintf(stderr, "DVB-S sync error\n");
									result = 1; running = false; break;
								}
								pRS204 = dvbsenco (TsBuffer+p*188) ;		
								
								int NbIQOutput=viterbi (pRS204,BuffIQ);
								if (!FEC) memset(BuffIQ, 0, NbIQOutput);
								
								int dibit=0;
								for(int k=0;k<NbIQOutput;k++)
								{
									for(int i=3;i>=0;i--)
									{
												PhaseBuffer[dibit++]=MapDVBS[(BuffIQ[k]>>(i*2))&0x3];
									
									}
									
									
								}	
								if (!emit(PhaseBuffer,dibit)) { result = 1; break; }
							}	
						}
						else 
						{
							if (ferror(tsfile)) { result = 1; break; }
							if(loop_mode_flag) {
								if (fseek(tsfile, 0, SEEK_SET)) { result = 1; break; }
							}
							else
								running=false;
						}
					
		}	
				

	}
	else
	{

		// Set the encoder up before the transmitter, so a parameter it will
		// not accept stops us while the carrier is still off.
		static uint32_t BuffAligned[4*2208/4];   // 4 output buffers, 2208 bytes apart
		 uchar	*IqBuffer=(uchar *)BuffAligned ;
		unsigned char TsBuffer[188];
		uint32_t Result=-1;
		Result=_dvbs2arm_control (1,(uintptr_t)IqBuffer) ;     // set DVB-S2 mode by passing buffer address
		if(Result==0) {fprintf(stderr,"dvbrf: DVB-S2 encoder rejected the output buffer\n");exit(1);}

  		Result=_dvbs2arm_control (2,FecS2) ;       // set FEC
		if(Result==0) {fprintf(stderr,"dvbrf: DVB-S2 encoder rejected FEC %s\n",FecArg);exit(1);}

	    Result=_dvbs2arm_control (3,RollOffS2) ;   // set rolloff
		if(Result==0) {fprintf(stderr,"dvbrf: DVB-S2 encoder rejected the rolloff\n");exit(1);}

		Result=_dvbs2arm_control (4,0) ;        // Get Efficiency
		fprintf(stderr,"DVB-S2 QPSK %s short frames, rolloff 0.%02x\n",FecArg,RollOffS2);
		fprintf(stderr,"Net Bitrate should be %f\n",Result*1e-6*SampleRate);

		if (!start(546*30*4)) result = 1;

		int PhaseBuffer[546*30]; //4 dibit by byte
		unsigned char *IQTempFrame=NULL;
		while(running && !result)
		{
			
						
						int nbread=fread(TsBuffer,sizeof(uchar),188,tsfile);
						const bool last = !nbread && feof(tsfile) && !loop_mode_flag && !ferror(tsfile);
						if(nbread==188 || last)
						{
							// The encoder drops byte 0 and assumes it was the
							// sync byte, so a misaligned file is silently
							// mangled rather than rejected.
							if (!last && TsBuffer[0] != 0x47) {
								fprintf(stderr, "DVB-S2 sync error\n");
								result = 1; break;
							}
							IQTempFrame = last ? dvbs2_finish() : _dvbs2arm_process_packet(TsBuffer);
							
							if(IQTempFrame!=NULL)
							{
								uint32_t *IQFrame=(uint32_t*)IQTempFrame;
								int symbol=0;	
								for(int i=0;i<546/2;i++)
								{
										for(int j=31;j>1;j--)
										{
											PhaseBuffer[symbol++]=MapDVBS[(((IQFrame[2*i]>>j)&1)<<1)|(((IQFrame[2*i+1]>>j)&1))];
											//printf("Symbol=%d\n",PhaseBuffer[symbol]);
										}
								}
								//printf("Symbol=%d\n",symbol);
								if (!emit(PhaseBuffer,symbol)) { result = 1; break; }
							}
							if (last) break;
						}
						else
						{
							if (nbread || ferror(tsfile)) { result = 1; break; }
							if(loop_mode_flag) {
								if (fseek(tsfile, 0, SEEK_SET)) { result = 1; break; }
							}
							else
								running=false;
						}

		}
	}
	if (sender) result |= finish_sender(sender);
	if (symbols && fflush(stdout)) result = 1;
	if (tsfile != stdin) fclose(tsfile);
	return result;
	
}	

