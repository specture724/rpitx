#include <unistd.h>
#include <librpitx/librpitx.h>
#include <stdio.h>
#include <cstring>
#include <signal.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>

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

bool running=true;

#define PROGRAM_VERSION "0.1"

void SimpleTestFileIQ(uint64_t Freq)
{
	
}

void print_usage(void)
{

fprintf(stderr,\
"\ndvbrf -%s\n\
Usage:\ndvbrf [-i File Input][-s Samplerate][-l] [-f Frequency] [-h Harmonic number] \n\
-i            path to Transport Stream File Input \n\
-s            SampleRate 10000-1000000 (symbols/s) \n\
-m            Mode : {dvbs,dvbs2}, default dvbs \n\
-c            Fec : dvbs {1/2,2/3,3/4,5/6,7/8,carrier} \n\
-c            dvbs2 {1/4,1/3,2/5,1/2,3/5,2/3,3/4,4/5,5/6,8/9} \n\
-r            dvbs2 rolloff : {0.35,0.25,0.20}, default 0.35 \n\
-f float      central frequency Hz(50 kHz to 1500 MHz),\n\
-l            loop mode for file input\n\
-n            Use harmonic number n\n\
-?            help (this help).\n\
\n\
dvbs2 is QPSK short frames, the ten code rates the standard defines for them.\n\
\n",\
PROGRAM_VERSION);

} /* end function print_usage */

static void
terminate(int num)
{
    
	if(running)
		fprintf(stderr,"Caught signal - Terminating %x\n",num);
	running=false;	
   
}

#define MAX_SAMPLERATE 1000000
#define MAX_FREQUENCY 1e9

int main(int argc, char* argv[])
{
	int a;
	int anyargs = 1;
	float SetFrequency=434e6;
	int SampleRate=48000;
	bool loop_mode_flag=false;
	char* FileName=NULL;
	int Harmonic=1;
	enum {typeiq_i16,typeiq_u8,typeiq_float,typeiq_double};
	int InputType=typeiq_i16;
	int Decimation=1;
	int FEC=-1;
	const char *FecArg=NULL;
	int FecS2=0x34;                 // 0x34 = 3/4, as the encoder numbers them
	int RollOffS2=0x35;             // 0x35, 0x25 or 0x20
	enum {DVBS,DVBS2};
	int DVB_Mode=DVBS;//
	int nbphase=4;
	while(1)
	{
		a = getopt(argc, argv, "i:f:s:n:lt:c:m:r:");
	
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
			SetFrequency = atof(optarg);
			break;
		case 's': // SampleRate (Only needeed in IQ mode)
			SampleRate = atoi(optarg);
			if(SampleRate>MAX_SAMPLERATE) 
			{
				
				
					 fprintf(stderr,"SampleRate too high : >%d sample/s",MAX_SAMPLERATE);
					 exit(1);
						
			};	
			break;
		case 'c': // FEC
			FecArg=optarg;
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
			if(strcmp("dvbs2",optarg)==0) DVB_Mode=DVBS2;
		break;		
		case 'n': // help
			Harmonic=atoi(optarg);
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

	if(FileName==NULL) {fprintf(stderr,"Need an input\n");exit(1);}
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
	 for (int i = 0; i < 0xb; i++) {
        struct sigaction sa;

        std::memset(&sa, 0, sizeof(sa));
        sa.sa_handler = terminate;
        sigaction(i, &sa, NULL);
    }

	FILE *tsfile=NULL;
	if(strcmp(FileName,"-")==0)
		tsfile=fopen("/dev/stdin","rb");
	else	
		tsfile=fopen(FileName,"rb");
	if (tsfile==NULL) 
	{	
		printf("input file issue\n");
		exit(0);
	}

	// The modulator runs a serialiser at carrier*phases, so the carrier has
	// a hard ceiling and UHF is reached on an odd harmonic. On the RP1 that
	// ceiling is the PIO clock; on the BCM2835 it is the PWM.
	double PhaseCeiling=RpitxPhaseMaxCarrier(nbphase);
	double ActualFrequency=SetFrequency;
	if(PhaseCeiling>0)
	{
		// The RP1 clock divider is quantised, so the fundamental cannot be
		// hit exactly and the error is multiplied by the harmonic. Search
		// the odd harmonics for the one whose achievable fundamental lands
		// closest to the frequency actually requested.
		double best=-1; int besth=0;
		for(int h=1;h<200;h+=2)
		{
			double fund=SetFrequency/(double)h;
			if(fund>PhaseCeiling) continue;
			double act=RpitxPhaseAchievable(fund,nbphase);
			if(act<=0) continue;
			double err=fabs(act*(double)h-SetFrequency);
			if(best<0||err<best){best=err;besth=h;ActualFrequency=act*(double)h;}
		}
		if(besth>0) Harmonic=besth;
		fprintf(stderr,"Transmitting on %.6f MHz (asked %.6f MHz, error %.1f kHz)\n",
			ActualFrequency/1e6,(double)SetFrequency/1e6,
			(ActualFrequency-(double)SetFrequency)/1e3);
	}
	else
	{
		while(SetFrequency*(float)(nbphase*2)/(float)Harmonic>1e9)
		{
			Harmonic+=2;
		}
	}
	if(Harmonic>1)
		fprintf(stderr,"Using harmonic %d : main frequency=%0.f\n",Harmonic,SetFrequency/(float)Harmonic);

	if(DVB_Mode==DVBS)
	{
		int FifoSize=204*100*4;
		int NumberofPhase=4;
		phasebasesender *dvbsmodul = NewPhaseSender(SetFrequency/Harmonic,SampleRate,NumberofPhase,14,FifoSize);
		padgpio pad;
		pad.setlevel(7);

		#define BURST_PACKET 10
		#define BURST_SIZE 204*BURST_PACKET
		int PhaseBuffer[BURST_SIZE*4*2]; //4 dibit by byte

		static uint32_t BuffAligned[256*2];
		static uchar	*TsBuffer=(uchar *)BuffAligned ;
		static unsigned char BuffIQ[204*2]; //QPSK 2bit per sample : 4 dibits by byte
		static uchar *pRS204=NULL;
		

		dvbsenco_init() ;
		viterbi_init(FEC);
		int MapDVBS[4]={0,3,1,2};//0,-pi/2,pi/2,pi
		while(running)
		{
			
						
						int nbread=fread(TsBuffer,sizeof(uchar),BURST_PACKET*188,tsfile);
						
						if(nbread>0)
						{
							if(TsBuffer[0]!=0x47) fprintf(stderr,"SYNC ERROR \n");
							for(int p=0;p<BURST_PACKET;p++)
							{	
								pRS204 = dvbsenco (TsBuffer+p*188) ;		
								
								int NbIQOutput=viterbi (pRS204,BuffIQ);
								
								int dibit=0;
								for(int k=0;k<NbIQOutput;k++)
								{
									for(int i=3;i>=0;i--)
									{
												PhaseBuffer[dibit++]=MapDVBS[(BuffIQ[k]>>(i*2))&0x3];
									
									}
									
									
								}	
								dvbsmodul->SetPhaseSamples(PhaseBuffer,NbIQOutput*4);
							}	
						}
						else 
						{
							printf("End of file\n");
							if(loop_mode_flag)
							fseek ( tsfile , 0 , SEEK_SET );
							else
								running=false;
						}
					
		}	
				

		dvbsmodul->stop();
		delete dvbsmodul;
	}
	else
	{
		int FifoSize=546*30*4;
		int NumberofPhase=4;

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
		printf("DVB-S2 QPSK %s short frames, rolloff 0.%02x\n",FecArg,RollOffS2);
		printf("Net Bitrate should be %f\n",Result*1e-6*SampleRate);

		phasebasesender *dvbs2modul = NewPhaseSender(SetFrequency/Harmonic,SampleRate,NumberofPhase,14,FifoSize);
		padgpio pad;
		pad.setlevel(7);

		int PhaseBuffer[546*30]; //4 dibit by byte
		unsigned char *IQTempFrame=NULL;
		int MapDVBS[4]={0,3,1,2};//0,-pi/2,pi/2,pi
		while(running)
		{
			
						
						int nbread=fread(TsBuffer,sizeof(uchar),188,tsfile);
						if(nbread==188)
						{
							// The encoder drops byte 0 and assumes it was the
							// sync byte, so a misaligned file is silently
							// mangled rather than rejected.
							if(TsBuffer[0]!=0x47) fprintf(stderr,"SYNC ERROR \n");
							IQTempFrame =_dvbs2arm_process_packet (TsBuffer);
							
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
								dvbs2modul->SetPhaseSamples(PhaseBuffer,symbol);
							}
							else
							{
								//printf("more\n");
							}	
						}
						else
						{
							printf("End of file\n");
							if(loop_mode_flag)
							fseek ( tsfile , 0 , SEEK_SET );
							else
								running=false;
						}

		}
		dvbs2modul->stop();
		delete dvbs2modul;				
	}
	
}	

