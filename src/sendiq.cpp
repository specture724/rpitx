#include <librpitx/librpitx.h>
#include <librpitx/rpi.h>
#include <samplerate.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>
#include <cerrno>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "finish_sender.h"

using IQ = std::complex<float>;
constexpr int burst = 4000;
constexpr int max_rate = 200000;
static volatile sig_atomic_t running = 1;
static void terminate(int) { running = 0; }

// 保持原有 SysV 共享内存布局。控制程序写入命令和数据后，最后设置 updated。
struct shared_memory_struct {
    bool updated;
    int command;
    float data;
    char common_data[1024];
};

struct Control {
    int id = -1;
    bool created = false;
    shared_memory_struct *block = nullptr;

    bool attach(key_t token) {
        id = shmget(token, sizeof(*block), IPC_CREAT | IPC_EXCL | 0600);
        if (id >= 0) created = true;
        else if (errno == EEXIST) id = shmget(token, sizeof(*block), 0);
        if (id < 0) { perror("shmget"); return false; }
        void *ptr = shmat(id, nullptr, 0);
        if (ptr == (void *)-1) { perror("shmat"); return false; }
        block = static_cast<shared_memory_struct *>(ptr);
        return true;
    }

    ~Control() {
        if (block && shmdt(block)) perror("shmdt");
        if (created && shmctl(id, IPC_RMID, nullptr)) perror("shmctl");
    }
};

enum Format { I16, U8, F32, F64 };

template<class T>
static int read_iq(FILE *file, IQ *dest, double bias, double scale)
{
    T data[2 * burst];
    size_t bytes = fread(data, 1, sizeof(data), file);
    if (!running) return 0;
    if (ferror(file)) { perror("sendiq input"); return -1; }
    if (bytes % (2 * sizeof(T))) { fprintf(stderr, "Incomplete IQ pair\n"); return -1; }
    int frames = bytes / (2 * sizeof(T));
    for (int i = 0; i < frames; ++i) {
        double re = (data[2*i] - bias) / scale, im = (data[2*i+1] - bias) / scale;
        if (!(std::fabs(re) <= FLT_MAX && std::fabs(im) <= FLT_MAX)) {
            fprintf(stderr, "IQ input outside float32 range\n");
            return -1;
        }
        dest[i] = IQ(re, im);
    }
    return frames;
}

static int usage()
{
    fprintf(stderr, "sendiq -i file|- [-t i16|u8|float|double] [-s 1..3200000] "
                    "[-f Hz] [-h harmonic] [-l] [-m token] [-d] [-p 0..7] [-S]\n"
                    "-S  Write converted float32 IQ pairs to stdout without GPIO\n"
                    "-d  DDS mode, fixed 10 Hz offset and drive selected by -p\n"
                    "-m  SysV control, default input format float\n");
    return 1;
}

int main(int argc, char **argv)
{
#ifdef RP1_INTERNAL_TEST
    extern const int rp1_internal_pin_count, rp1_internal_clock_output;
    if (rp1_internal_pin_count || rp1_internal_clock_output || !host_is_rp1()) return 1;
#endif
    const char *filename = nullptr;
    int input_rate = 48000, harmonic = 1, mode = MODE_IQ;
    double frequency = 434e6;
    float drive = 0.1f;
    bool loop = false, offline = false, typed = false;
    Format format = I16;
    key_t token = 0;
    int option;
    while ((option = getopt(argc, argv, "Si:f:s:m:p:h:ldt:")) != -1) {
        char *end;
        long n;
        switch (option) {
        case 'S': offline = true; break;
        case 'l': loop = true; break;
        case 'd': mode = MODE_FREQ_A; break;
        case 'i': filename = optarg; break;
        case 'f':
            frequency = strtod(optarg, &end);
            if (*end || !(frequency >= 1 && frequency <= 1.6e9)) return usage();
            break;
        case 'p':
            drive = strtof(optarg, &end);
            if (end == optarg || *end || !(drive >= 0 && drive <= 7)) return usage();
            break;
        case 's':
        case 'h':
        case 'm':
            errno = 0;
            n = strtol(optarg, &end, 10);
            if (errno || *end || !n || n > INT_MAX || n < INT_MIN) return usage();
            if (option == 'm') token = n;
            else if (n < 1) return usage();
            else if (option == 'h') harmonic = n;
            else if (n <= 3200000) input_rate = n;
            else return usage();
            break;
        case 't':
            typed = true;
            if (!strcmp(optarg, "i16")) format = I16;
            else if (!strcmp(optarg, "u8")) format = U8;
            else if (!strcmp(optarg, "float")) format = F32;
            else if (!strcmp(optarg, "double")) format = F64;
            else return usage();
            break;
        default: return usage();
        }
    }
    if (!filename || optind != argc || (offline && (loop || token))) return usage();
    if (token && !typed) format = F32;
    for (int sig : {SIGINT, SIGTERM, SIGHUP, SIGPIPE}) {
        struct sigaction sa = {};
        sa.sa_handler = terminate;
        sigemptyset(&sa.sa_mask);
        if (sigaction(sig, &sa, nullptr)) return 1;
    }
    FILE *file = !strcmp(filename, "-") ? stdin : fopen(filename, "rb");
    if (!file) { perror(filename); return 1; }
    struct stat st;
    const unsigned stride[] = {4, 2, 8, 16};
    if (fstat(fileno(file), &st) || (loop && (file == stdin || !S_ISREG(st.st_mode))) ||
        (S_ISREG(st.st_mode) && (!st.st_size || st.st_size % stride[format]))) {
        fprintf(stderr, "Invalid IQ file size or loop input\n");
        return 1;
    }
    Control control;
    if (token && !control.attach(token)) return 1;
    const int factor = (input_rate + max_rate - 1) / max_rate;
    const int rate = (input_rate + factor/2) / factor;
    SRC_STATE *filter = nullptr;
    if (factor > 1) {
        int error = 0;
        filter = src_new(SRC_SINC_FASTEST, 2, &error);
        if (!filter) { fprintf(stderr, "%s\n", src_strerror(error)); return 1; }
    }
    fprintf(stderr, "IQ rate %d -> %d Hz\n", input_rate, rate);
    IQ input[burst], output[burst];
    iqbasesender *sender = nullptr;
    int result = 0;
    bool received = false;
    while (running) {
        int count;
        switch (format) {
        case I16: count = read_iq<int16_t>(file, input, 0, 32768); break;
        case U8: count = read_iq<uint8_t>(file, input, 127.5, 128); break;
        case F32: count = read_iq<float>(file, input, 0, 1); break;
        case F64: count = read_iq<double>(file, input, 0, 1); break;
        default: return 1;
        }
        if (!running) break;
        if (count < 0 || (!count && !received)) { result = 1; break; }
        if (count) received = true;
        const bool last = feof(file) && !loop;
        if (loop && feof(file)) {
            if (fseek(file, 0, SEEK_SET)) { perror("seek"); result = 1; break; }
            received = false;
        }
        IQ *samples = input;
        if (filter) {
            SRC_DATA data = {};
            data.data_in = reinterpret_cast<float *>(input);
            data.data_out = reinterpret_cast<float *>(output);
            data.input_frames = count;
            data.output_frames = burst;
            data.src_ratio = double(rate) / input_rate;
            data.end_of_input = last;
            int error = src_process(filter, &data);
            if (error || data.input_frames_used != count) {
                fprintf(stderr, "IQ resampling failed: %s\n", src_strerror(error));
                result = 1;
                break;
            }
            samples = output;
            count = data.output_frames_gen;
        }
        if (!count) {
            if (last) break;
            continue;
        }
        auto *cmd = control.block;
        bool pending = cmd && __atomic_load_n(&cmd->updated, __ATOMIC_ACQUIRE);
        if (pending) {
            float value = cmd->data;
            switch (cmd->command) {
            case 1111: mode = MODE_IQ; break;
            case 2222: mode = MODE_FREQ_A; break;
            case 3333:
                if (!(value >= 0 && value <= 7)) result = 1;
                else drive = value;
                break;
            case 4444:
                if (!(value >= 1 && value <= 1.6e9)) { result = 1; break; }
                if (sender && host_is_rp1() &&
                    (rp1::use_pll(uint64_t(value)) != rp1::use_pll(uint64_t(frequency)) ||
                     rp1::use_serial(uint64_t(value)) != rp1::use_serial(uint64_t(frequency)))) {
                    result = finish_sender(sender);
                    sender = nullptr;
                } else if (sender) sender->Retune(value, rate);
                frequency = value;
                break;
            default: result = 1;
            }
            if (result) { fprintf(stderr, "Invalid or failed control command\n"); break; }
        }
        if (mode == MODE_FREQ_A)
            for (int i = 0; i < count; ++i) samples[i] = IQ(10, drive);
        if (offline) {
            if (fwrite(samples, sizeof(IQ), count, stdout) != size_t(count)) { result = 1; break; }
        } else {
            if (!sender) sender = NewIqSender(frequency, rate, 14, burst * 4, mode);
            if (!sender || !sender->ok()) { result = 1; break; }
            if (sender->GetMode() != mode) sender->SetMode(mode);
            if (pending) {
                fprintf(stderr, "IQ command %d mode=%d frequency=%.0f drive=%g\n",
                        cmd->command, mode, frequency, drive);
                __atomic_store_n(&cmd->updated, false, __ATOMIC_RELEASE);
            }
            sender->SetIQSamples(samples, count, harmonic);
            if (!sender->ok()) { result = 1; break; }
        }
        if (last) break;
    }
    if (sender) result |= finish_sender(sender);
    if (filter) src_delete(filter);
    if (file != stdin && fclose(file)) result = 1;
    if (offline && fflush(stdout)) result = 1;
    return result;
}
