#include <unistd.h>
#include <librpitx/librpitx.h>
#include "optparse.h"
#include "../finish_sender.h"
#include <vector>
#include <climits>
#include <signal.h>
#include <inttypes.h>

static volatile sig_atomic_t running = 1;

struct Bitdata
{
	double active;
	uint32_t duration; // 纳秒
	uint32_t padding;
};

static void print_usage()
{
	fprintf(stderr,
		"usage: sendook [options] \"binary code\" | sendook [options] -i file\n"
		"-h  help\n"
		"-v  verbose (with -d, list samples)\n"
		"-d  dry run, do not send anything\n"
		"-f  frequency in Hz (default 433.92M, max 1.6G)\n"
		"-0, -1  bit durations in us (default 500 each, minimum 10)\n"
		"-g  bit gap in us (default 500, minimum 10)\n"
		"-r  repeats (default 3)\n"
		"-p  pause between messages in us (default 1000)\n"
		"-m  modulation 0=OOK, 1=OOK_PWM, 2=OOK_PPM (default 0)\n"
		"-i  read native Bitdata records from file\n"
		"Binary code accepts 0, 1 and spaces.\n"
		"Example: sendook -d -v -f 868.3M -0 500 -1 250 1010101001010101\n");
}

static void terminate(int)
{
	running = 0;
}

// Pi4 每 10 微秒使用两个 32 字节的 DMA 控制块和一个数据字。
// 给末尾两个槽和整页分配留出空间，避免页数乘以页大小时溢出。
constexpr uint32_t MIN_DURATION = 10;
constexpr uint32_t MAX_DURATION = ((INT_MAX - 4096) / (2 * 32 + 4) - 2) * MIN_DURATION;

struct Message
{
	std::vector<ooktimingbasesender::SampleOOKTiming> samples;
	uint32_t duration = 0;

	bool append(unsigned char value, uint32_t us)
	{
		if (us < MIN_DURATION || us > MAX_DURATION - duration) return false;
		samples.push_back({value, us});
		duration += us;
		return true;
	}

	bool encode(const char *bits, int mode, uint32_t zero, uint32_t one, uint32_t gap)
	{
		for (; *bits; ++bits) {
			if (*bits == ' ') continue;
			if (*bits != '0' && *bits != '1') return false;
			bool high = *bits == '1';
			uint32_t us = high ? one : zero;
			if (mode == 0) {
				if (!append(high, us)) return false;
			} else {
				// PWM 改变高电平宽度，PPM 改变低电平间隔。
				if (!append(1, mode == 1 ? us : gap) ||
				    !append(0, mode == 1 ? gap : us)) return false;
			}
		}
		return !samples.empty();
	}

	bool read_file(FILE *file)
	{
		Bitdata bit;
		size_t bytes;
		while ((bytes = fread(&bit, 1, sizeof(bit), file)) != 0) {
			// 保留原来的纳秒转整微秒规则，转换状态前先检查浮点值。
			if (bytes != sizeof(bit) || (bit.active != 0 && bit.active != 1) ||
			    !append(bit.active == 1, bit.duration / 1000)) return false;
		}
		return !samples.empty() && feof(file) && !ferror(file);
	}
};

int main(int argc, char *argv[])
{
	uint32_t freq = 433920000, zero = 500, one = 500, gap = 500;
	int repeats = 3, pause = 1000, mode = 0;
	bool dryrun = false, filemode = false, verbose = false;
	for (int sig : {SIGINT, SIGTERM, SIGHUP}) {
		struct sigaction sa = {};
		sa.sa_handler = terminate;
		sigaction(sig, &sa, nullptr);
	}
	int a;
	while ((a = getopt(argc, argv, "f:0:1:g:r:p:m:hvdi")) != -1) {
		switch (a) {
		case 'f': freq = checked_number(a, optarg, 1, 1600000000, true); break;
		case '0': zero = checked_number(a, optarg, MIN_DURATION, MAX_DURATION, true); break;
		case '1': one = checked_number(a, optarg, MIN_DURATION, MAX_DURATION, true); break;
		case 'g': gap = checked_number(a, optarg, MIN_DURATION, MAX_DURATION, true); break;
		case 'r': repeats = checked_number(a, optarg, 1, INT_MAX); break;
		case 'p': pause = checked_number(a, optarg, 0, INT_MAX); break;
		case 'm': mode = checked_number(a, optarg, 0, 2); break;
		case 'h': print_usage(); return 0;
		case 'v': verbose = true; dbg_setlevel(dbg_getlevel() + 1); break;
		case 'd': dryrun = true; break;
		case 'i': filemode = true; break;
		default: print_usage(); return 1;
		}
	}
	if (argc - optind != 1) {
		print_usage();
		return 1;
	}
	Message message;
	bool valid;
	if (filemode) {
		FILE *file = fopen(argv[optind], "rb");
		if (!file) {
			perror(argv[optind]);
			return 1;
		}
		valid = message.read_file(file);
		if (fclose(file)) return 1;
	} else {
		valid = message.encode(argv[optind], mode, zero, one, gap);
	}
	if (!valid) {
		fprintf(stderr, "Invalid bits or duration (minimum 10 us per sample, maximum %u us per message).\n", MAX_DURATION);
		return 1;
	}
	printf("Frequency set to : %" PRIu32 "Hz \n", freq);
	if (filemode) {
		printf("Reading data from file %s.\n", argv[optind]);
	} else {
		printf("Modulation: %d \n", mode);
		printf("Bit duration 0 : %uus ; 1 : %uus\n", zero, one);
		printf("Bit gap = %uus \n", gap);
	}
	printf("Send message %d times with a pause of %dus\n", repeats, pause);
	dbg_printf(1, "Send %zu bits, with a total duration of %u us.\n",
	           message.samples.size(), message.duration);
	if (dryrun) {
		puts("Dry run mode enabled : no message will be sent");
		if (verbose) {
			for (const auto &sample : message.samples)
				printf("sample %u %zu us\n", unsigned(sample.value), sample.duration);
		}
		return 0;
	}
	if (!running) return 1;
	auto *sender = NewOokTiming(freq, message.duration);
	if (!sender) return 1;
	for (int i = 0; i < repeats && running && sender->ok(); ++i) {
		sender->SendMessage(message.samples.data(), message.samples.size());
		if (running && sender->ok() && i < repeats - 1) usleep(pause);
	}
	return finish_sender(sender);
}
