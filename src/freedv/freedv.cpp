#include "../fm_tones.h"
#include <librpitx/rpi.h>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

int main(int argc, char **argv)
{
    bool offline = argc > 1 && !strcmp(argv[1], "-S");
    if (offline) { ++argv; --argc; }
    if (argc < 3 || argc > 4) {
        fprintf(stderr, "usage: freedv [-S] vco.rf frequency_Hz [symbols_per_second]\n");
        return 1;
    }
    char *end;
    double frequency = strtod(argv[2], &end);
    if (*end || !(frequency >= 1 && frequency <= 1.6e9)) return 1;
    long rate = 400;
    if (argc == 4) {
        rate = strtol(argv[3], &end, 10);
        if (*end || rate < 1 || rate > INT32_MAX / 10) return 1;
    }
    FILE *file = fopen(argv[1], "rb");
    if (!file) { perror(argv[1]); return 1; }
    struct stat st;
    if (fstat(fileno(file), &st) || (S_ISREG(st.st_mode) &&
            (!st.st_size || st.st_size % sizeof(int16_t)))) {
        fclose(file);
        return 1;
    }
    FmTones tones;
    if (!tones.start(frequency, offline, rate * 10)) { fclose(file); return 1; }
    if (!offline && !host_is_rp1()) {
        padgpio pad;
        pad.setlevel(7);
    }
    int16_t hz;
    size_t bytes = 0;
    bool received = false;
    while (tones.active() && (bytes = fread(&hz, 1, sizeof(hz), file)) == sizeof(hz)) {
        float block[10];
        std::fill_n(block, 10, hz);
        tones.sweep(block, 10);
        received = true;
    }
    int error = !received || bytes || ferror(file);
    if (fclose(file)) error = 1;
    return error | tones.finish();
}
