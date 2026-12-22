#pragma once
#include <stdint.h>

/* The Control adapter needs the VM calling convention, not the private
 * math, synthesis and graphics definitions in internal.h. */
typedef union ArtCell {
    int32_t i;
    uint32_t u;
    float f;
    void *p;
} ArtCell;

/* s points at argument zero, also the result slot for a returning native. */
typedef void (*ArtNative)(unsigned id, ArtCell *s);

#ifdef G1_APP_HOST
/* Verified ( -- ) entries only. Caller reserves turn fuel and supplies
 * compiler-sized stacks. Return 0 on fault, exhaustion or dirty STOP. */
int control_run(const uint8_t *code, ArtNative native, ArtCell *data,
                const uint8_t **ret, unsigned *fuel, const unsigned *fault);
#endif
