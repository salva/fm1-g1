#include <stdio.h>
#include "../app/startup.h"

int main(void)
{
    uint8_t src[1640];
    G1Launch launch;
    unsigned n = fread(src, 1, sizeof src, stdin);
    if (ferror(stdin) || !startup_run(&launch, src, n)) return 1;
    for (unsigned i = 0; i < 38; ++i) {
        FsName name = i < 19 ? launch.program[i] :
                      i < 36 ? launch.preset[i-19] :
                      i == 36 ? launch.mixed : launch.drums;
        for (unsigned j = 0; j < 8; ++j, name >>= 8)
            if (putchar(name & 255) == EOF) return 1;
    }
    return fflush(stdout) != 0;
}
