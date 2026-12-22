/* Map 4 counterpart to the BSP bounds harness. The runner prepends its
 * real OTA framing, host, NOR model, and ldr_core.c to this translation unit. */
#include <assert.h>
#include "migrate_loader.h"
_Static_assert(OTA_AREA == STG_LO && OTA_RES == STG_HI-256 && MIG_TABLE == STG_LO &&
               MIG_RECEIPT == OTA_RES-256, "staging layout mismatch");

static void viol(const char *why, int kind, uint32_t off, uint32_t n) { abort(); }
static void tb_op(int kind, uint32_t off, const uint8_t *p, uint32_t n)
{
    assert(off >= 0x4000 && off+n <= 0xff000);
    if (off >= STG_LO && off < STG_HI) {
        if (in_finish) assert(off == STG_REC_SEC && kind == OP_ERASE);
        else assert(off == MIG_RECEIPT && kind == OP_PROG && n == 16);
    }
}

static void restart(void)
{
    memcpy(nor, before, NOR_SIZE);
    op_index = in_finish = 0;
    cut_at = -1;
}

static void verified(void)
{
    assert(in_finish && !memcmp(nor, before, 0x4000));
    assert(!memcmp(nor+0xff000, before+0xff000, 4096));
    assert(!memcmp(nor+0x4000, h_fl+0x4000, STG_LO-0x4000));
    assert(!memcmp(nor+STG_HI, h_fl+STG_HI, 0xff000-STG_HI));
}

int main(void)
{
    h_fl_off = sizeof h_hdr;
    h_fl_size = NOR_SIZE;
    assert(fread(before, 1, NOR_SIZE, stdin) == NOR_SIZE);
    assert(fread(h_hdr, 1, h_fl_off, stdin) == h_fl_off);
    assert(fread(h_fl, 1, NOR_SIZE, stdin) == NOR_SIZE);
    memset(before+STG_LO, 255, STG_HI-STG_LO);
    ota_record(before+OTA_RES, 80);
    assert(ldr_is_record(before+OTA_RES) && ota_rd32(before+OTA_RES+72) == STG_LO);
    restart();
    nor[0xa3150] ^= 1;
    assert(!mig_session() && op_index == 1 && in_finish);
    assert(nor[0xa3150] == (before[0xa3150]^1));
    restart();
    h_fl[0x85000] ^= 1;
    assert(mig_session() && !op_index);
    h_fl[0x85000] ^= 1;
    assert(!mig_session());
    verified();
    long count = op_index;
    /* Torn receipt, first erase/page, middle, and final app publication. */
    long cuts[] = {0, 1, 2, count/2, count-18, count-2};
    for (volatile unsigned i = 0; i < sizeof cuts/sizeof cuts[0]; i++) {
        restart();
        cut_at = cuts[i];
        if (!setjmp(cut_jmp)) { mig_session(); abort(); }
        assert(!in_finish && !memcmp(nor+OTA_RES, before+OTA_RES, 80));
        cut_at = -1;
        assert(!mig_session());
        verified();
    }
    fprintf(stderr, "Migration: stale source and corruption rejected, %ld operations, six cuts resumed\n", count);
    return fwrite(nor, 1, NOR_SIZE, stdout) != NOR_SIZE;
}
