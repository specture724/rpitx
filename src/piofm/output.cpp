#include "output.h"
#include <librpitx/piofmdmasync.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

static volatile sig_atomic_t running = 1;
static void interrupt(int) { running = 0; }

int play_pio(uint64_t carrier, uint32_t rate, float *deviation, size_t count, unsigned window)
{
    rp1::PioTiming timing;
    for (size_t i = 0; i < count; ++i) {
        uint32_t p, x;
        if (!timing.encode(double(carrier) + deviation[i], rate, rp1::Wave::FM, p, x)) {
            fprintf(stderr, "Invalid PIO frequency or rate at sample %zu\n", i);
            return 1;
        }
    }
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) std::signal(sig, interrupt);
    constexpr size_t span = 0x30000;
    void *mapping = nullptr;
    if (window) {
        int fd = open("/dev/gpiomem0", O_RDONLY | O_SYNC);
        if (fd < 0) { perror("gpiomem0"); return 1; }
        mapping = mmap(nullptr, span, PROT_READ, MAP_SHARED, fd, 0);
        close(fd);
        if (mapping == MAP_FAILED) { perror("mmap"); return 1; }
    }
    piofmdmasync sender(carrier, rate, 0, 0);
    if (!sender.ok()) {
        if (mapping) munmap(mapping, span);
        return 1;
    }
    std::atomic<bool> finished(false);
    std::thread monitor;
    if (window) {
        monitor = std::thread([&] {
            // RIO_IN 只反映采样时的电平，轮询结果仅作活动检测。
            auto pins = static_cast<volatile uint32_t *>(mapping) + 0x10008/4;
            using Clock = std::chrono::steady_clock;
            auto start = Clock::now();
            unsigned last = (*pins >> 4) & 1, transitions = 0;
            while (!finished.load()) {
                unsigned level = (*pins >> 4) & 1;
                transitions += level != last;
                last = level;
                auto now = Clock::now();
                double elapsed = std::chrono::duration<double>(now - start).count();
                if (elapsed * rate >= window) {
                    printf("%.6f s, transitions=%u, observed=%.0f Hz\n",
                           elapsed, transitions, transitions / (2 * elapsed));
                    start = now;
                    transitions = 0;
                }
            }
        });
    }
    for (size_t i = 0; running && sender.ok() && i < count; i += 128)
        sender.SetFrequencySamples(deviation + i, std::min<size_t>(128, count - i));
    int status = sender.stop();
    finished.store(true);
    if (monitor.joinable()) monitor.join();
    if (mapping) munmap(mapping, span);
    return status != 0;
}
