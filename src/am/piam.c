#include "../audio_rf.h"

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "-e"))
        return convert_audio(argc - 1, argv + 1, 0.5, 0.5);
    return convert_audio(argc, argv, 1.0, 0);
}
