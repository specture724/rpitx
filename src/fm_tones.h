#pragma once
#include <algorithm>
#include <csignal>
#include <cstdio>
#include <unistd.h>
#include <librpitx/librpitx.h>
#include "finish_sender.h"

static volatile sig_atomic_t running = 1;

// -S 仅将 float32 频偏样本写到标准输出。
class FmTones {
    fmbasesender *sender = nullptr;
    unsigned remainder = 0;
    bool failed = false;
public:
    bool start(double frequency, bool offline, unsigned rate = 100000) {
        struct sigaction sa = {};
        sa.sa_handler = [](int){ running = 0; };
        for (int sig : {SIGINT, SIGTERM, SIGHUP})
            if (sigaction(sig, &sa, nullptr)) return false;
        if (!offline) sender = NewFmSender(frequency, rate, 14, rate == 200000 ? 4096 : 1024);
        return true;
    }

    bool active() const { return running && !failed && (!sender || sender->ok()); }

    void sweep(float *values, unsigned count) {
        if (sender) sender->SetFrequencySamples(values, count);
        else if (fwrite(values, sizeof(float), count, stdout) != count) failed = true;
    }

    // 固定音调模式以 100 kHz 采样。
    void play(float hz, unsigned tenths_us) {
        tenths_us += remainder;
        remainder = tenths_us % 100;
        int samples = tenths_us / 100;
        while (samples && active()) {
            if (!sender) {
                float block[1024];
                int count = std::min(samples, 1024);
                std::fill_n(block, count, hz);
                if (fwrite(block, sizeof(float), count, stdout) != size_t(count)) failed = true;
                samples -= count;
                continue;
            }
            int available = sender->GetBufferAvailable();
            if (available <= 512) {
                usleep(10);
                continue;
            }
            int index = sender->GetUserMemIndex();
            int count = std::min(samples, available);
            for (int j = 0; j < count && active(); ++j)
                sender->SetFrequencySample(index + j, hz);
            samples -= count;
        }
    }

    int finish(bool continuous = false) {
        int status = sender ? finish_sender(sender) : fflush(stdout);
        return failed || status || (!running && !continuous);
    }
};
