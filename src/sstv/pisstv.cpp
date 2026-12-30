#include "../fm_tones.h"
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

static void header(FmTones &tones)
{
    tones.play(0, 5000000);
    for (int hz : {1900,1500,1900,1500,2300,1500,2300,1500})
        tones.play(hz, 1000000);
    tones.play(1900, 3000000);
    tones.play(1200, 100000);
    tones.play(1900, 3000000);
    tones.play(1200, 300000);
    // Martin 1 的 VIS 码 44，低位在前，最高位为偶校验。
    for (int i = 0; i < 8; ++i)
        tones.play((0xac >> i) & 1 ? 1100 : 1300, 300000);
    tones.play(1200, 300000);
}

int main(int argc, char **argv)
{
    bool offline = argc > 1 && !strcmp(argv[1], "-S");
    if (offline) { ++argv; --argc; }
    if (argc != 3) {
        fprintf(stderr, "usage: pisstv [-S] picture.rgb frequency_Hz\n");
        return 1;
    }
    char *end;
    double frequency = strtod(argv[2], &end);
    if (*end || !(frequency >= 1 && frequency <= 1.6e9 - 2300)) return 1;
    FILE *input = fopen(argv[1], "rb");
    if (!input) { perror(argv[1]); return 1; }
    struct stat st;
    if (fstat(fileno(input), &st) || (S_ISREG(st.st_mode) && st.st_size != 320*256*3)) {
        fprintf(stderr, "pisstv: expected 320x256 RGB input\n");
        fclose(input);
        return 1;
    }
    FmTones tones;
    if (!tones.start(frequency, offline)) { fclose(input); return 1; }
    header(tones);
    int status = 0;
    for (int line = 0; line < 256 && tones.active(); ++line) {
        unsigned char rgb[320][3];
        if (fread(rgb, 1, sizeof(rgb), input) != sizeof(rgb)) {
            fprintf(stderr, "pisstv: incomplete RGB row\n");
            status = 1;
            break;
        }
        tones.play(1200, 48620);
        tones.play(1500, 5720);
        for (int channel : {1, 2, 0}) {
            for (auto &pixel : rgb)
                tones.play(1500 + pixel[channel] * 800.0 / 255, 4576);
            tones.play(1500, 5720);
        }
    }
    if (fclose(input)) status = 1;
    if (!status && tones.active()) {
        tones.play(2300, 3000000);
        tones.play(1200, 100000);
        tones.play(2300, 1000000);
        tones.play(1200, 300000);
        tones.play(0, 5000000);
    }
    return tones.finish() | status;
}
