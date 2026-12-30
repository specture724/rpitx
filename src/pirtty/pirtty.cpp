#include "../fm_tones.h"
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <vector>

// 两张表按相同的键位排列，码字按发送顺序从高位依次取出。
static const char figures[] = " \r\n1234567890-\a@!&#'()\"/:;?,.";
static const char letters[] = " \r\nQWERTYUIOPASDFGHJKLZXCVBNM";
static const unsigned char codes[] = {
    4,8,2,29,25,16,10,1,21,28,12,3,13,24,20,18,22,11,5,26,30,9,17,23,14,15,19,6,7
};
static_assert(sizeof(figures) == sizeof(letters) && sizeof(letters) == sizeof(codes)+1,
              "Baudot table size");

int main(int argc, char **argv)
{
    bool offline = argc > 1 && !strcmp(argv[1], "-S");
    if (offline) { ++argv; --argc; }
    if (argc != 4 || !*argv[3]) {
        fprintf(stderr, "usage: pirtty [-S] frequency_Hz space_Hz text\n");
        return 1;
    }
    char *end;
    double frequency = strtod(argv[1], &end);
    if (*end || !(frequency >= 1 && frequency <= 1.6e9)) return 1;
    long space = strtol(argv[2], &end, 10);
    if (*end || space <= 0 || space >= 50000 - 170 || frequency + space + 170 > 1.6e9)
        return 1;
    std::vector<unsigned char> words;
    int shift = 0;
    for (const char *p = argv[3]; *p; ++p) {
        int c = std::toupper(static_cast<unsigned char>(*p));
        const char *table = strchr(figures, c) ? figures : letters;
        const char *key = strchr(table, c);
        if (!key) {
            fprintf(stderr, "pirtty: unsupported Baudot character\n");
            return 1;
        }
        int next = table == figures ? 27 : 31;
        if (key - table > 2 && shift != next) {
            words.push_back(next);
            shift = next;
        }
        words.push_back(codes[key - table]);
        // 部分接收机遇到空格后自动切回字母，下一组显式指定换挡。
        if (c == ' ') shift = 0;
    }
    FmTones tones;
    if (!tones.start(frequency, offline)) return 1;
    const int mark = space + 170;
    const unsigned bit = 220000;
    tones.play(mark, 3 * bit);
    for (unsigned char word : words) {
        if (!tones.active()) break;
        tones.play(space, bit);
        for (int mask = 16; mask; mask >>= 1)
            tones.play(word & mask ? mark : space, bit);
        tones.play(mark, bit * 3 / 2);
    }
    tones.play(mark, 3 * bit);
    return tones.finish();
}
