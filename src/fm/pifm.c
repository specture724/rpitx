#include "../audio_rf.h"

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "-n"))
        return convert_audio(argc - 1, argv + 1, 7000.0, 0);
    return convert_audio(argc, argv, 12000.0, 0);
}
