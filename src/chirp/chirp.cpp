#include "../fm_tones.h"
#include <cstdlib>
#include <cstring>
#include <cmath>

int main(int argc, char **argv)
{
    bool offline = argc > 1 && !strcmp(argv[1], "-S");
    if (offline) { ++argv; --argc; }
    if (argc != 4) {
        fprintf(stderr, "usage: pichirp [-S] frequency_Hz bandwidth_Hz seconds\n");
        return 1;
    }
    char *end;
    double frequency = strtod(argv[1], &end);
    if (*end || !(frequency >= 1 && frequency <= 1.6e9)) return 1;
    double width = strtod(argv[2], &end);
    if (*end || !(width > 0 && frequency > width / 2 && frequency + width / 2 <= 1.6e9))
        return 1;
    constexpr int rate = 200000;
    double seconds = strtod(argv[3], &end);
    if (*end || !(seconds >= 2.0 / rate && seconds < INT64_MAX / rate)) return 1;
    const int64_t count = std::llround(seconds * rate);
    const int64_t up = count / 2;
    FmTones tones;
    if (!tones.start(frequency, offline, rate)) return 1;
    do {
        for (int64_t i = 0; i < count && tones.active();) {
            float values[1024];
            int n = std::min<int64_t>(1024, count - i);
            for (int j = 0; j < n; ++j, ++i) {
                // 奇数长度时，下降段多一个采样点。
                double phase = i < up ? double(i) / up : double(count - i) / (count - up);
                values[j] = width * (phase - 0.5);
            }
            tones.sweep(values, n);
        }
    } while (!offline && tones.active());
    return tones.finish(!offline);
}
