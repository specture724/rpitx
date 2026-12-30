#include <codec2/freedv_api.h>
#include <cstdio>
#include <cmath>
#include <vector>

int main()
{
    auto *rx = freedv_open(FREEDV_MODE_800XA);
    if (!rx) return 1;
    const int rate = freedv_get_modem_sample_rate(rx);
    if (rate <= 0 || rate % 4000) return 1;
    std::vector<short> input;
    std::vector<short> speech(freedv_get_n_max_speech_samples(rx));
    double phase = 0;
    float offset;
    while (fread(&offset, sizeof(offset), 1, stdin) == 1) {
        for (int i = 0; i < rate / 4000; ++i) {
            input.push_back(std::lround(12000 * std::cos(phase)));
            phase = std::remainder(phase + 2 * M_PI * offset / rate, 2 * M_PI);
        }
    }
    size_t pos = 0;
    int blocks = 0, synced = 0, samples = 0;
    while (pos < input.size()) {
        int n = freedv_nin(rx);
        if (n <= 0) return 1;
        if (pos + n > input.size()) break;
        int count = freedv_rx(rx, speech.data(), input.data() + pos);
        pos += n;
        ++blocks;
        if (freedv_get_sync(rx) && count > 0) {
            ++synced;
            samples += count;
        }
    }
    printf("FreeDV 800XA: %d Hz, %zu modem samples, %d/%d blocks synced, %d speech samples\n",
           rate, input.size(), synced, blocks, samples);
    freedv_close(rx);
    return ferror(stdin) || blocks < 10 || synced < blocks * 0.9;
}
