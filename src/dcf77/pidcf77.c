// DCF77，原作者 Jonas Woerner、Evariste F5OEO。
#include "../samplerf.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static unsigned char bits[59];

static void bcd(int start, int count, int value)
{
    unsigned code = value / 10 * 16 + value % 10;
    for (int i = 0; i < count; ++i)
        bits[start + i] = (code >> i) & 1;
}

static void parity(int start, int end)
{
    for (int i = start; i < end; ++i)
        bits[end] ^= bits[i];
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: pidcf77 output.rfa (48000 samples/s)\n");
        return 1;
    }
    if (setenv("TZ", "Europe/Berlin", 1)) return 1;
    tzset();
    time_t now = time(NULL);
    if (now == (time_t)-1) return 1;
    time_t next = now - now % 60 + 60;
    time_t later = now + 3600;
    struct tm t, current, future;
    if (!localtime_r(&next, &t) || !localtime_r(&now, &current) ||
        !localtime_r(&later, &future)) return 1;
    bits[16] = current.tm_isdst != future.tm_isdst;
    bits[17] = t.tm_isdst > 0;
    bits[18] = !bits[17];
    bits[20] = 1;
    bcd(21, 7, t.tm_min);
    bcd(29, 6, t.tm_hour);
    bcd(36, 6, t.tm_mday);
    bcd(42, 3, t.tm_wday ? t.tm_wday : 7);
    bcd(45, 5, t.tm_mon + 1);
    bcd(50, 8, t.tm_year % 100);
    parity(21, 28);
    parity(29, 35);
    parity(36, 58);

    FILE *out = fopen(argv[1], "wb");
    if (!out) { perror(argv[1]); return 1; }
    // 每个块长 100 毫秒，第 59 秒保持完整载波。
    static samplerf_t block[2][4800];
    for (int i = 0; i < 4800; ++i) {
        block[0][i] = (samplerf_t){1.0, 20833, 0};
        block[1][i] = (samplerf_t){0.15, 20833, 0};
    }
    for (int second = 0; second < 60; ++second) {
        for (int i = 0; i < 10; ++i) {
            int reduced = second < 59 && i <= bits[second];
            if (fwrite(block[reduced], sizeof(samplerf_t), 4800, out) != 4800) {
                perror(argv[1]);
                fclose(out);
                return 1;
            }
        }
    }
    if (fclose(out)) { perror(argv[1]); return 1; }
    return 0;
}
