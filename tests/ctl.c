/* Host XIP and native adapter for ctl_vm.py. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "../core/artcell.h"
#include "control_abi.h"

static struct { uint8_t raw[1640]; } fs;
#include "../app/ctl.h"

static unsigned fault, calls, fail_at;

static void native(unsigned id, ArtCell *s)
{
    ++calls;
    printf(" %u", id);
    for (unsigned i = 0; i < ctl_size(ctl_types[id][0]); ++i)
        printf(":%u", s[i].u);
    if (calls == fail_at) {
        fault = 1;
        return;
    }
    if (ctl_types[id][1]) s->u = 0;
    if (id == CW_BUSY_Q && fail_at == 999) s->u = 2;
    if (id == CW_SUBMIT) s->u = 42;
    if (id == CW_NOW && calls == 1) s->u = 1;
    if (id == CW_NOW && calls == 2) s->u = 3;
}

static void checks(void)
{
    ArtCell s[8];
    unsigned sp = 2;
    assert(!ctl_invoke(CW_SUBMIT, native, s, &sp, &fault));
    sp = 8;
    assert(!ctl_invoke(CW_KEYS, native, s, &sp, &fault));
    assert(!ctl_invoke(63, native, s, &sp, &fault));
    sp = 9;
    assert(!ctl_invoke(CW_CONSUME, native, s, &sp, &fault));
    assert(!calls);

    /* Hold a real read-only mapping; ask the kernel to copy a byte into it. */
    uint8_t *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(p != MAP_FAILED);
    memcpy(p, "CTL1\2\1\0\1", 8);
    memcpy(p + 18, "lease", 6);
    assert(!mprotect(p, 4096, PROT_READ));
    assert(ctl_bind(p, 35));
    int fd[2];
    assert(!pipe(fd) && write(fd[1], "x", 1) == 1);
    assert(syscall(SYS_read, fd[0], p + 18, 1) == -1 && errno == EFAULT);
    close(fd[0]);
    close(fd[1]);
    memset(fs.raw, 0xff, sizeof fs.raw);
    assert(!strcmp(ctl_text(0), "lease") && !ctl_text(1) && !ctl_text(~0u));
    unsigned fuel = 2;
    assert(!ctl_run(2, native, &fuel, &fault));
    assert(ctl_run(0, native, &fuel, &fault) && fuel == 1);
    assert(!ctl_bind(NULL, 0) && !ctl_text(0));
    assert(!munmap(p, 4096));
    assert(!ctl_run(1, native, &fuel, &fault) && fuel == 1);
}

int main(void)
{
    checks();
    unsigned n, fuel;
    while (scanf("%u %u %u", &n, &fuel, &fail_at) == 3) {
        assert(getchar() == '\n');
        uint8_t *p = malloc(n ? n : 1);
        assert(p && fread(p, 1, n, stdin) == n);
        static const uint8_t prior[35] = "CTL1\2\1\0\1";
        assert(ctl_bind(prior, sizeof prior) && ctl_text(0));
        calls = fault = 0;
        if (!ctl_bind(p, n)) {
            assert(!ctl_text(0) && !ctl_run(0, native, &fuel, &fault));
            puts("bad");
        } else {
            memset(fs.raw, 0xaa, sizeof fs.raw);
            for (unsigned i = 0; i < p[5]; ++i)
                assert(!strcmp(ctl_text(i), (char *)p + n - 17 * (p[5] - i)));
            assert(!ctl_text(p[5]));
            printf("ok");
            int ok = ctl_run(0, native, &fuel, &fault) && ctl_run(1, native, &fuel, &fault);
            printf(" /%d %u %u\n", ok, fuel, fault);
            assert(!ctl_bind(NULL, 0));
        }
        free(p);
    }
    assert(feof(stdin));
    return 0;
}
