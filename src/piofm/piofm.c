#include "output.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    double carrier = 1e6, dev = 50e3, rate = 192000, tone = 1000, seconds = 1;
    const char *path = NULL;
    unsigned window = 0;
    int opt;
    while ((opt = getopt(argc, argv, "f:d:r:t:i:vn:")) != -1) {
        if (opt == 'i') { path = optarg; continue; }
        if (opt == 'v') { window = 1000; continue; }
        if (!optarg) return 1;
        char *end;
        double value = strtod(optarg, &end);
        if (end == optarg || *end || !isfinite(value)) return 1;
        switch (opt) {
            case 'f': carrier = value; break;
            case 'd': dev = value; break;
            case 'r': rate = value; break;
            case 't': tone = value; break;
            case 'n': seconds = value; break;
            default: return 1;
        }
    }
    if (optind != argc || rate < 1 || rate != floor(rate) || rate > UINT32_MAX ||
        seconds * rate < 1 || seconds * rate > UINT32_MAX / 8 ||
        carrier != floor(carrier) || carrier <= fabs(dev) || carrier + fabs(dev) > 20e6 ||
        (!path && fabs(tone) >= rate / 2)) {
        fprintf(stderr, "Invalid carrier, deviation, rate, duration or tone\n");
        return 1;
    }
    size_t count = (size_t)(rate * seconds);
    float *offsets = malloc(count * sizeof(*offsets));
    if (!offsets) { perror("samples"); return 1; }
    if (path) {
        FILE *in = fopen(path, "rb");
        if (!in) { perror(path); free(offsets); return 1; }
        size_t i = 0;
        int16_t pcm;
        while (i < count) {
            size_t n = fread(&pcm, 1, sizeof(pcm), in);
            if (!n) break;
            if (n != sizeof(pcm)) { fprintf(stderr, "Incomplete PCM sample\n"); i = 0; break; }
            offsets[i++] = dev * pcm / 32768.0;
        }
        int error = ferror(in);
        fclose(in);
        if (!i || error) { fprintf(stderr, "Invalid PCM input\n"); free(offsets); return 1; }
        count = i;
    } else {
        for (size_t i = 0; i < count; ++i) {
            int16_t pcm = (int16_t)(30000 * sin(2 * M_PI * tone * i / rate));
            offsets[i] = dev * pcm / 32768.0;
        }
    }
    printf("piofm: carrier=%.0f dev=%.0f rate=%.0f samples=%zu\n", carrier, dev, rate, count);
    int result = play_pio(carrier, rate, offsets, count, window);
    free(offsets);
    return result;
}
