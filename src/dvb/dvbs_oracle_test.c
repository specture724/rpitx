#include <stdint.h>
#include <stdio.h>

extern void dvbsenco_init(void);
extern unsigned char *dvbsenco(unsigned char *);

int main(void)
{
    unsigned char packet[204] = {0x47};
    uint32_t state = 12345;
    dvbsenco_init();
    for (int n = 0; n < 2000; ++n) {
        packet[0] = 0x47;
        for (int i = 1; i < 188; ++i) {
            state = state * 1103515245u + 12345u;
            packet[i] = (state >> 16) ^ (n * 31 + i);
        }
        if (fwrite(dvbsenco(packet), 1, 204, stdout) != 204)
            return 1;
    }
    return fflush(stdout) != 0;
}
