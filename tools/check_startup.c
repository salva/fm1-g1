#include <stdio.h>
#include "../app/startup.h"
#if G1_CTL_VM
#include "../core/artcell.h"
#include "control_abi.h"
static struct { uint8_t raw[1640]; } fs;
#include "../app/ctl.h"
#endif

int main(int argc, char **argv)
{
#if G1_CTL_VM
    if (argc == 2 && !strcmp(argv[1], "verify")) {
        uint8_t image[4097];
        unsigned n = fread(image, 1, sizeof image, stdin);
        return ferror(stdin) || n > 4096 || !ctl_bind(image, n);
    }
#else
    (void)argv;
#endif
    if (argc != 1) return 1;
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
#if G1_CTL_VM
    for (unsigned j = 0; j < 8; ++j)
        if (putchar((launch.control >> (8*j)) & 255) == EOF) return 1;
#endif
    return fflush(stdout) != 0;
}
