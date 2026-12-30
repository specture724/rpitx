#include "output.h"

int main(void)
{
    // 六个 100 毫秒符号，在 10 kHz 和 20 kHz 之间交替。
    float offsets[] = {0, 10000, 0, 10000, 0, 10000};
    return play_pio(10000, 10, offsets, 6, 1);
}
