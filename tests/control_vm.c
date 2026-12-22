#include <assert.h>
#include "../core/artforth.h"

enum { STOP = 0, RET, CALL, ONE = 162, NATIVE = 174 };
enum { READ, WRITE };
static unsigned fault, reads, writes, fail_read;

static void native(unsigned id, ArtCell *s) {
    if (id == READ) {
        ++reads;
        if (fail_read) fault = 1;
        else s->u = 42;
    } else {
        assert(id == WRITE && s->u == 42);
        ++writes;
    }
}

int main(void) {
    /* CALL read ; write STOP ; read: READ ( -- u ) RET */
    static const uint8_t entry[] = {CALL, 6, 0, NATIVE + 2, WRITE, STOP, NATIVE + 1, READ, RET};
    static const uint8_t dirty_data[] = {ONE, STOP};
    static const uint8_t dirty_ret[] = {CALL, 4, 0, STOP, STOP};
    ArtCell data[1];
    const uint8_t *ret[1];
    unsigned fuel = 6;
    assert(control_run(entry, native, data, ret, &fuel, &fault));
    assert(fuel == 1 && reads == 1 && writes == 1);
    assert(control_run(entry + 5, native, data, ret, &fuel, &fault));
    assert(!fuel && !control_run(entry, native, data, ret, &fuel, &fault));

    fuel = 3;
    assert(!control_run(entry, native, data, ret, &fuel, &fault));
    assert(!fuel && reads == 2 && writes == 1 && !fault);
    fuel = 4;
    assert(!control_run(dirty_data, native, data, ret, &fuel, &fault));
    assert(!control_run(dirty_ret, native, data, ret, &fuel, &fault));
    assert(!fuel);

    fail_read = 1;
    fuel = 8;
    assert(!control_run(entry, native, data, ret, &fuel, &fault));
    assert(fault && fuel == 6 && reads == 3 && writes == 1);
    assert(!control_run(entry, native, data, ret, &fuel, &fault));
    assert(fuel == 6 && reads == 3 && writes == 1);
    return 0;
}
