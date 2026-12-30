#include "samplerf.h"
#include <sndfile.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>

static int convert_audio(int argc, char **argv, double scale, double offset)
{
    if (argc < 2 || argc > 3) {
        fprintf(stderr, "usage: %s input.wav [output.ft]\n", argv[0]);
        return 1;
    }
    const char *output = argc == 3 ? argv[2] : "out.ft";
    struct stat src, dst;
    if (stat(argv[1], &src)) { perror(argv[1]); return 1; }
    if (!stat(output, &dst) && src.st_dev == dst.st_dev && src.st_ino == dst.st_ino) {
        fprintf(stderr, "Input and output must differ\n");
        return 1;
    }
    SF_INFO info = {0};
    SNDFILE *input = sf_open(argv[1], SFM_READ, &info);
    if (!input) { fprintf(stderr, "%s\n", sf_strerror(NULL)); return 1; }
    if (info.frames <= 0 || info.samplerate != 48000 || (info.channels != 1 && info.channels != 2)) {
        fprintf(stderr, "Expected mono or stereo at 48000 Hz\n");
        sf_close(input);
        return 1;
    }
    FILE *out = fopen(output, "wb");
    if (!out) { perror(output); sf_close(input); return 1; }
    float data[2 * 1024];
    samplerf_t records[1024];
    sf_count_t frames;
    int failed = 0;
    while ((frames = sf_readf_float(input, data, 1024)) > 0) {
        for (int i = 0; i < frames; ++i) {
            double x = info.channels == 1 ? data[i] : (data[2*i] + data[2*i+1]) * 0.5;
            if (!isfinite(x)) { failed = 1; break; }
            if (offset) x = x > 1 ? 1 : (x < -1 ? -1 : x);
            records[i] = (samplerf_t){x * scale + offset, 1000000000 / 48000, 0};
        }
        if (failed) break;
        if (fwrite(records, sizeof(*records), frames, out) != (size_t)frames) {
            perror(output);
            failed = 1;
            break;
        }
    }
    if (sf_error(input)) { fprintf(stderr, "%s\n", sf_strerror(input)); failed = 1; }
    if (sf_close(input)) failed = 1;
    if (fclose(out)) { perror(output); failed = 1; }
    return failed;
}
