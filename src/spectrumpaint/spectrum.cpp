
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <cstring>
#include <errno.h>
#include <stdint.h>
#include <math.h>
#include <signal.h>
#include <fcntl.h>

#include <librpitx/librpitx.h>
#include <librpitx/rpi.h>
#include "../finish_sender.h"

static const unsigned int IMAGE_WIDTH = 320;

static iqbasesender *fmmod = NULL;
static volatile sig_atomic_t running = 1;
static int FilePicture = -1;

/* Original rpitx spectrum-painting algorithm: each horizontal line of the
 * 320-pixel picture becomes one 320-sample row.  The real part selects the
 * frequency bin and the imaginary part encodes the Y (luma) level. */
int ProcessPicture(float Excursion)
{
	unsigned char Line[IMAGE_WIDTH];
	std::complex<float> sample[IMAGE_WIDTH];

	while (running && fmmod->ok())
	{
		ssize_t NbRead = read(FilePicture, Line, sizeof(Line));
		if (NbRead < 0)
		{
			if (errno == EINTR && running)
				continue;
			return running ? 1 : 0;
		}
		if (NbRead != (ssize_t)sizeof(Line))
			return NbRead != 0;

		for (unsigned int Row = 0; Row < IMAGE_WIDTH; Row++)
		{
			sample[Row] = std::complex<float>(
				((float)Row / (float)IMAGE_WIDTH - 0.5f) * Excursion,
				(float)Line[Row] / 64.0f);
		}
		fmmod->SetIQSamples(sample, IMAGE_WIDTH, 1);
	}
	return 0;
}

static void terminate(int num)
{
	running = 0;
}

int main(int argc, char **argv)
{
	double frequency = 144.5e6;
	float Excursion = 100000.0f;
	uint32_t SampleRate = 10000;
	int FifoSize = 35000;

	if (argc < 3)
	{
		printf("usage : spectrum picture.Y frequency(Hz) Excursion(Hz) "
		       "[SampleRate(Hz)]\n");
		return 1;
	}

	FilePicture = open(argv[1], O_RDONLY);
	if (FilePicture < 0)
	{
		fprintf(stderr, "spectrumpaint: cannot open %s: %s\n",
			argv[1], strerror(errno));
		return 1;
	}

	frequency = atof(argv[2]);
	if (argc > 3)
		Excursion = atof(argv[3]);
	if (argc > 4)
		SampleRate = (uint32_t)strtoul(argv[4], NULL, 0);
	else if (host_is_rp1() && frequency > RPITX_PIO_MAX_CARRIER)
		SampleRate = 1000;

	if (!SampleRate || !(frequency >= 1 && frequency <= 1.6e9 &&
	    Excursion > 0 && Excursion < 2 * frequency)) return 1;
	for (int i : {SIGINT, SIGTERM, SIGHUP})
	{
		struct sigaction sa;
		std::memset(&sa, 0, sizeof(sa));
		sa.sa_handler = terminate;
		sigaction(i, &sa, NULL);
	}

	fprintf(stderr, "spectrumpaint: carrier %.0f Hz, excursion %.0f Hz, "
		"sample rate %u Hz\n", (double)frequency, (double)Excursion,
		SampleRate);
	fmmod = NewIqSender((uint64_t)frequency, SampleRate, 14, FifoSize,
			    MODE_FREQ_A);
	int result = ProcessPicture(Excursion);
	close(FilePicture);
	return result | finish_sender(fmmod);
}
