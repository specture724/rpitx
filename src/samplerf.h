#ifndef RPITX_SAMPLERF_H
#define RPITX_SAMPLERF_H
#include <stdint.h>

typedef struct {
    double Frequency;
    uint32_t WaitForThisSample;
    uint32_t reserved;
} samplerf_t;
#endif
