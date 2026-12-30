#include <unistd.h>
#include <librpitx/librpitx.h>
#include <librpitx/rpi.h>
#include "stdio.h"
#include <cstring>
#include <memory>
#include <signal.h>
#include <stdlib.h>

static volatile sig_atomic_t running = 1;

#define PROGRAM_VERSION "0.1"


void print_usage(void)
{

fprintf(stderr,\
"\ntune -%s\n\
Usage:\ntune  [-f Frequency] [-h] \n\
-f float      frequency carrier Hz(50 kHz to 1500 MHz),\n\
-e exit immediately without killing the carrier,\n\
-s disconnect matching RP1 clock outputs on GPIO4/6 (keeps pll_video),\n\
-p set clock ppm instead of ntp adjust\n\
-d int        Pi 5 only: output drive in mA - 2, 4, 8 or 12 (default 12)\n\
-h            help (this help).\n\
\n",\
PROGRAM_VERSION);

} /* end function print_usage */

static void
terminate(int)
{
	running = 0;
}

int main(int argc, char* argv[])
{
	int a;
	int anyargs = 0;
	// double, not float: a float only carries ~7 digits, which quantises a
	// UHF carrier to ~32 Hz steps and throws away the synthesiser's
	// sub-Hz resolution.
	double SetFrequency = 434e6;
	dbg_setlevel(1);
	bool NotKill=false;
	bool StopOnly=false;
  bool ppmSet = false;
  int driveMa = 12;
	float ppm = 0.0f;
  char * endptr = NULL;
	while(1)
	{
		a = getopt(argc, argv, "f:ehp:d:s");
	
		if(a == -1) 
		{
			if(anyargs) break;
			else a='h'; //print usage and exit
		}
		anyargs = 1;	

		switch(a)
		{
		case 'f': // Frequency
      SetFrequency = strtod(optarg, &endptr);
      if (endptr == optarg || *endptr || !std::isfinite(SetFrequency) ||
          SetFrequency < 1 || SetFrequency >= static_cast<double>(UINT64_MAX)) {
        fprintf(stderr, "tune: not a valid frequency - '%s'\n", optarg);
        exit(1);
      }
			break;
		case 'd': // pad drive strength in mA (RP1 supports 2/4/8/12)
      if (strcmp(optarg, "2") && strcmp(optarg, "4") &&
          strcmp(optarg, "8") && strcmp(optarg, "12")) {
        fprintf(stderr, "tune: drive must be 2, 4, 8 or 12 mA\n");
        return 1;
      }
      driveMa = atoi(optarg);
      break;
		case 'e': //End immediately
			NotKill=true;
			break;
		case 's':
			StopOnly=true;
			break;
		case 'p': //ppm
      ppm = strtof(optarg, &endptr);
      if (endptr == optarg || *endptr || !std::isfinite(ppm) || ppm <= 0.0f || ppm >= 1e6f) {
        fprintf(stderr, "tune: not a valid ppm - '%s'", optarg);
        exit(1);
      }
      ppmSet = true;
			break;	
		case 'h': // help
			print_usage();
			exit(1);
			break;
		case -1:
        	break;
		case '?':
			if (isprint(optopt) )
 			{
 				fprintf(stderr, "tune: unknown option `-%c'.\n", optopt);
 			}
			else
			{
				fprintf(stderr, "tune: unknown option character `\\x%x'.\n", optopt);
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

	
	
	if (StopOnly) {
		if (!host_is_rp1()) {
			fprintf(stderr, "tune: -s requires RP1\n");
			return 1;
		}
		clkgpio clock;
		clock.StopRP1All();
		return 0;
	}

	for (int i : {SIGINT, SIGTERM, SIGHUP, SIGQUIT}) {
		struct sigaction sa = {};
		sigemptyset(&sa.sa_mask);
		sa.sa_handler = terminate;
		if (sigaction(i, &sa, NULL) < 0) {
			perror("tune: sigaction");
			return 1;
		}
	}

	if (!host_is_rp1()) {
		generalgpio gengpio;
		gengpio.setpulloff(4);
		padgpio pad;
		pad.setlevel(7);
	}
	std::unique_ptr<clkgpio> clk(new clkgpio);
	clk->SetAdvancedPllMode(true);
	if (ppmSet)
		clk->Setppm(ppm);
	clk->SetRP1Drive(driveMa);
	if (!running || clk->SetCenterFrequency(SetFrequency, 10) < 0 ||
	    (!clk->pi_is_rp1 && clk->SetFrequency(0) < 0) || !running) {
		fprintf(stderr, "tune: clock setup failed or interrupted\n");
		return 1;
	}
	clk->enableclk(4);
	if (NotKill && running) {
		// 只有显式指定 -e 才保留运行中的时钟。
		clk.release();
		return 0;
	}
	while (running)
		sleep(1);
	clk->disableclk(4);
	if (!clk->pi_is_rp1)
		clk->disableclk(20);
	return 0;
}
