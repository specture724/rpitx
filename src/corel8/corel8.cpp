
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/mman.h>

#include <librpitx/librpitx.h>
#include "costas8.h"
#include "../finish_sender.h"

volatile sig_atomic_t running=1;

static bool parseFrequency(const char *arg, double &frequency)
{
    char *end;
    errno = 0;
    frequency = strtod(arg, &end);
    return !errno && end != arg && !*end && !arg[strspn(arg, "+-0123456789.eE")]
        && frequency >= 1 && frequency <= 1.6e9;
}

void wait_every(
  int minute
) {
  time_t t;
  struct tm* ptm;
  for(;running;){
    time(&t);
    ptm = gmtime(&t);
    if((ptm->tm_min % minute) == 0 && ptm->tm_sec == 0) break;
    usleep(1000);
  }
  usleep(1000000); // wait another second
}

static void
terminate(int num)
{
    running=false;
   
}


int main(int argc, char **argv)
{
    const bool offline = argc > 1 && !strcmp(argv[1], "-S");
    const int first = offline ? 2 : 1;
    double frequency;
    if (argc != first + 2 || !parseFrequency(argv[first], frequency)) {
        fprintf(stderr, "usage: corel8 [-S] frequency(Hz) Message\n");
        return 1;
    }
    const auto *message = reinterpret_cast<const unsigned char *>(argv[first + 1]);
    const size_t length = strlen(argv[first + 1]);
    constexpr int SR = 4, Deviation = 4, Upsample = 100, FifoSize = 8 * 21;
    if (!length || length > 20) return 1;

    // 同步行和各字节共用同一张表，上采样由发送器完成。
    unsigned char TabSymbol[FifoSize];
    int count = 0;
    for (size_t i = 0; i <= length; ++i) {
        unsigned index = i ? message[i - 1] : 1;
        if (index >= sizeof(Costas8) / sizeof(Costas8[0])) return 1;
        for (unsigned char tone : Costas8[index])
            TabSymbol[count++] = tone - 1;
    }
    if (offline) {
        printf("{\"symbol_rate\":%d,\"spacing_hz\":%d,\"upsample\":%d,\"symbols\":[",
               SR, Deviation, Upsample);
        for (int i = 0; i < count; ++i)
            printf("%s%d", i ? "," : "", TabSymbol[i]);
        puts("]}");
        return fflush(stdout) || ferror(stdout);
    }
	for (int i : {SIGINT, SIGTERM, SIGHUP}) {
        struct sigaction sa;

        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = terminate;
        sigaction(i, &sa, NULL);
    }

	
		
    auto *fsk = NewFskBurst(frequency, SR, Deviation, 14, FifoSize, Upsample, 0.4);
    dbg_setlevel(1);
    while(running && fsk->ok())
    {
        fprintf(stderr,"Wait next minute\n");
        wait_every(1);
        if(!running) break;
        fprintf(stderr,"Begin Tx\n");
        if (running) fsk->SetSymbols(TabSymbol, count);
    }    
	return finish_sender(fsk);
}
	



