#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C"
#endif
int play_pio(uint64_t carrier, uint32_t rate, float *deviation, size_t count, unsigned window);
