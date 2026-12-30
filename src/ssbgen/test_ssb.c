#include "ssb_gen.h"
#include <sndfile.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int raw = 0, band = MODULE_SSB_USB, opt;
    while ((opt = getopt(argc, argv, "SL")) != -1) {
        if (opt == 'S') raw = 1;
        else if (opt == 'L') band = MODULE_SSB_LSB;
        else return 1;
    }
    if (argc - optind < 1 || argc - optind > (raw ? 1 : 2)) {
        fprintf(stderr, "Usage: %s [-L] [-S] input.wav [output.wav]\n", argv[0]);
        return 1;
    }
    const char *source = argv[optind];
    const char *output = argc - optind == 2 ? argv[optind + 1] : "out.wav";
    struct stat src, dst;
    if (stat(source, &src)) { perror(source); return 1; }
    if (!raw && !stat(output, &dst) && src.st_dev == dst.st_dev && src.st_ino == dst.st_ino)
        return 1;
    SF_INFO info = {0};
    SNDFILE *in = sf_open(source, SFM_READ, &info);
    if (!in) { fprintf(stderr, "%s\n", sf_strerror(NULL)); return 1; }
    int channels = info.channels;
    if (info.samplerate != 48000 || (channels != 1 && channels != 2) || info.frames <= 0) {
        fprintf(stderr, "Expected nonempty 48000 Hz mono or stereo audio\n");
        sf_close(in);
        return 1;
    }
    SF_INFO format = {.samplerate = 48000, .channels = 2, .format = SF_FORMAT_WAV | SF_FORMAT_FLOAT};
    SNDFILE *out = raw ? NULL : sf_open(output, SFM_WRITE, &format);
    if (!raw && !out) { fprintf(stderr, "%s\n", sf_strerror(NULL)); sf_close(in); return 1; }

    ssb_init(0);
    float data[2048], iq[2048];
    sf_count_t frames;
    int failed = 0;
    while ((frames = sf_readf_float(in, data, 1024)) > 0) {
        for (int i = 0; i < frames; ++i) {
            float x = channels == 1 ? data[i] : (data[2*i] + data[2*i+1]) * 0.5f;
            ssb(x, band, &iq[2*i], &iq[2*i+1]);
        }
        if (raw ? fwrite(iq, sizeof(float) * 2, frames, stdout) != (size_t)frames
                : sf_writef_float(out, iq, frames) != frames) {
            failed = 1;
            break;
        }
    }
    if (sf_error(in)) failed = 1;
    if (sf_close(in)) failed = 1;
    if (raw ? fflush(stdout) : sf_close(out)) failed = 1;
    return failed;
}
