#include "../fm_tones.h"
#include <cstdlib>
#include <cstring>

int main(int argc, char **argv)
{
    bool offline = argc > 1 && !strcmp(argv[1], "-S");
    if (offline) { ++argv; --argc; }
    if (argc != 3) {
        fprintf(stderr, "usage: foxhunt [-S] frequency_Hz shift_Hz\n");
        return 1;
    }
    char *end;
    double frequency = strtod(argv[1], &end);
    if (*end || !(frequency >= 1 && frequency <= 1.6e9 - 1100)) return 1;
    double second = 1100 + strtod(argv[2], &end);
    // 两个音调是相对载频的直接频偏。
    if (end == argv[2] || *end || !(frequency + second >= 1 && frequency + second <= 1.6e9))
        return 1;
    FmTones tones;
    if (!tones.start(frequency, offline)) return 1;
    do {
        tones.play(1100, 10000000);
        tones.play(second, 10000000);
    } while (!offline && tones.active());
    return tones.finish(!offline);
}
