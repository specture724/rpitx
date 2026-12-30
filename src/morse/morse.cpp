#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <librpitx/librpitx.h>
#include "../finish_sender.h"

static volatile sig_atomic_t interrupted = 0;

static void request_stop(int sig)
{
	interrupted = sig;
}

static const char *morse_code(unsigned char ch)
{
	static const char *const letters[] = {
		".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..",
		".---", "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.",
		"...", "-", "..-", "...-", ".--", "-..-", "-.--", "--.."
	};
	static const char *const digits[] = {
		"-----", ".----", "..---", "...--", "....-", ".....", "-....",
		"--...", "---..", "----."
	};
	if (ch >= '0' && ch <= '9') return digits[ch - '0'];
	if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
	return ch >= 'A' && ch <= 'Z' ? letters[ch - 'A'] : nullptr;
}

static bool encode(const char *msg, std::vector<unsigned char> &units)
{
	// 连续空格只分隔一次，末尾补足一个词间隔，PARIS 共 50 个单位。
	unsigned gap = 0;
	for (; *msg; ++msg)
	{
		if (*msg == ' ')
		{
			if (!units.empty()) gap = 7;
			continue;
		}
		const char *code = morse_code(*msg);
		if (!code) return false;
		units.insert(units.end(), gap, 0);
		for (; *code; ++code)
		{
			units.insert(units.end(), *code == '.' ? 1 : 3, 1);
			if (code[1]) units.push_back(0);
		}
		gap = 3;
	}
	if (units.empty()) return false;
	units.insert(units.end(), 7, 0);
	return true;
}

static double number(const char *arg)
{
	char *end;
	double value = strtod(arg, &end);
	return *end ? 0 : value;
}

int main(int argc, char **argv)
{
	const bool offline = argc > 1 && !strcmp(argv[1], "-S");
	if (argc != 4 + offline)
	{
		fprintf(stderr, "usage: %s [-S] frequency_Hz WPM \"message\"\n"
		        "  -S  write raw 0/1 bytes to stdout and timing JSON to stderr\n", argv[0]);
		return 1;
	}
	const double freq = number(argv[1 + offline]);
	const double wpm = number(argv[2 + offline]);
	std::vector<unsigned char> units;
	if (!(freq >= 1 && freq <= 1.6e9 && wpm >= 1 && wpm <= 1000) ||
	    !encode(argv[3 + offline], units))
	{
		fprintf(stderr, "Expected 1..1600000000 Hz, 1..1000 WPM and letters or digits separated by spaces\n");
		return 1;
	}

	// Pi 4 的 PCM 频率取整，1200 倍采样使千分之一 WPM 对应 1 Hz。
	// Pi 5 直接按符号率计时。两者每个单位均为 1.2/WPM 秒。
	const unsigned upsample = 1200;
	float rate = wpm / 1.2;
	// 避免浮点舍入让整赫兹的目标频率在截断后少 1 Hz。
	if (rate * upsample < std::round(wpm * 1000))
		rate = std::nextafter(rate, HUGE_VALF);

	// 两种后端都会阻塞并在每批结束时关断载波，只在静音处切分。
	// 最长的划加一个静音需要四个单位，限制批长也限制了 DMA 内存。
	const unsigned capacity = std::max(4u, std::min(24u, unsigned(rate)));
	struct sigaction action = {};
	action.sa_handler = request_stop;
	sigemptyset(&action.sa_mask);
	if (sigaction(SIGINT, &action, nullptr) || sigaction(SIGTERM, &action, nullptr))
		return 1;

	ookbasesender *sender = nullptr;
	if (offline)
		fprintf(stderr, "{\"rate\":%.9g,\"upsample\":%u,\"capacity\":%u}\n",
		        rate, upsample, capacity);
	else
		sender = NewOokBurst(freq, rate, 14, capacity, upsample);

	int status = 0;
	for (size_t start = 0; start < units.size() && !interrupted; )
	{
		size_t end = std::min(start + capacity, units.size());
		while (units[end - 1]) --end;
		if (offline)
		{
			if (fwrite(units.data() + start, 1, end - start, stdout) != end - start)
			{
				status = 1;
				break;
			}
		}
		else
		{
			if (!sender->ok()) break;
			sender->SetSymbols(units.data() + start, end - start);
		}
		start = end;
	}
	if (offline)
	{
		if (fflush(stdout)) status = 1;
	}
	else
		status = finish_sender(sender);
	return interrupted ? 128 + interrupted : status;
}
