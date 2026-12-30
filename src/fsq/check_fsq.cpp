#include <cstdio>
#include <string>
#include "crc8.h"
#include "fsq_varicode.cxx"

// 直接引用 fldigi 发布包中的两个源文件。输出 2 波特的参考频偏。
int main(int argc, char **argv)
{
    if (argc != 3) return 1;
    std::string call = argv[1];
    std::string message = "  \n" + call + ":" + CRC8().sval(call) + argv[2] + "  \b  ";
    unsigned previous = 0;
    for (unsigned char c : message) {
        for (int i = 0; i < 2; ++i) {
            int symbol = fsq_varicode[c][i];
            if (i && !symbol) continue;
            previous = (previous + symbol + 1) % 33;
            float hz = 1000 + previous * 3.0 * 12000 / 4096;
            for (int j = 0; j < 1000; ++j)
                if (fwrite(&hz, sizeof(hz), 1, stdout) != 1) return 1;
        }
    }
    return fflush(stdout) != 0;
}
