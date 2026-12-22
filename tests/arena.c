#include <assert.h>
#include <stdio.h>
#include "../app/rtos/arena.h"

enum { OWNERS = 16, PINS = 4, BYTES = 257, DMA = 1, STORAGE = 2 };
static struct {
    Arena arena;
    ArenaGrant grants[OWNERS];
    ArenaPin pins[PINS];
    unsigned char bytes[BYTES + 2];
} fixture;

/* Rejections must preserve even the serial, inactive slots and backing bytes. */
#define REJECT(expr) do { \
    unsigned char saved[sizeof fixture]; \
    memcpy(saved, &fixture, sizeof fixture); \
    assert(!(expr)); \
    assert(!memcmp(saved, &fixture, sizeof fixture)); \
} while (0)

static Arena *start(size_t size)
{
    assert(size <= BYTES);
    memset(fixture.bytes, 0xab, sizeof fixture.bytes);
    Arena *a = &fixture.arena;
    assert(arena_init(a, fixture.bytes + 1, size, fixture.grants, OWNERS,
                      fixture.pins, PINS));
    return a;
}

static void bounds(void)
{
    Arena *a = start(64);
    REJECT(arena_init(a, a->base, SIZE_MAX, fixture.grants, OWNERS, NULL, 0));
    REJECT(arena_open(a, 0, SIZE_MAX, 8));
    REJECT(arena_open(a, 0, 1, 0));
    REJECT(arena_open(a, 0, 1, 3));
    REJECT(arena_open(a, 1, 1, 1));
    assert((uintptr_t)a->base % 8);
    REJECT(arena_open(a, 0, 64, 8));
    ArenaId id = arena_open(a, 0, 9, 8);
    unsigned char *p = arena_at(a, id, 0, 9);
    assert(p && !((uintptr_t)p % 8) && p + 9 > a->base + 56);
    assert(arena_at(a, id, 8, 1) == p + 8);
    REJECT(arena_at(a, id, 9, 1));
    REJECT(arena_at(a, id, SIZE_MAX, 2));
    REJECT(arena_at(a, id, 2, SIZE_MAX));
    REJECT(arena_at(a, id, 0, 0));
    assert(arena_close(a, id));

    ArenaId blocks[4];
    for (unsigned i = 0; i < 4; i++) {
        blocks[i] = arena_open(a, 0, 16, 1);
        assert(arena_at(a, blocks[i], 0, 16) == a->base + 48 - 16 * i);
    }
    assert(arena_close(a, blocks[0]) && arena_close(a, blocks[2]));
    REJECT(arena_open(a, 0, 17, 1));
    assert(arena_close(a, blocks[1]));
    id = arena_open(a, 0, 48, 1);
    assert(arena_at(a, id, 0, 48) == a->base + 16);
    assert(arena_close(a, blocks[3]) && arena_close(a, id));
}

/* One immutable program, two instance-local cells. */
static void step(Arena *a, ArenaId id)
{
    unsigned char *cell = arena_at(a, id, 0, 1);
    assert(cell);
    ++*cell;
}

static void cancellation(void)
{
    Arena *a = start(32);
    ArenaId root = arena_open(a, 0, 8, 1);
    ArenaId other = arena_open(a, 0, 8, 1);
    step(a, root);
    step(a, root);
    step(a, other);
    assert(*(unsigned char *)arena_at(a, root, 0, 1) == 2);
    assert(*(unsigned char *)arena_at(a, other, 0, 1) == 1);

    /* A failed open unwinds just its partial subtree. */
    ArenaId partial = arena_open(a, root, 8, 1);
    assert(partial && arena_open(a, partial, 8, 1));
    REJECT(arena_open(a, partial, 1, 1));
    assert(arena_close(a, partial) && a->count == 2);
    REJECT(arena_open(a, partial, 1, 1));

    ArenaId child = arena_open(a, root, 8, 1);
    ArenaId opening = arena_open(a, child, 8, 1);
    ArenaId first = arena_pin(a, opening, DMA);
    ArenaId second = arena_pin(a, opening, DMA);
    ArenaId save = arena_pin(a, child, STORAGE);
    assert(first && second && first != second && save);
    unsigned char *held = arena_at(a, opening, 0, 8);
    assert(held);
    *held = 42;
    /* Fault during initialization: supervisor closes without a finalizer. */
    assert(arena_close(a, root));
    REJECT(arena_close(a, child));
    REJECT(arena_at(a, root, 0, 1));
    REJECT(arena_at(a, opening, 0, 1));
    REJECT(arena_open(a, opening, 0, 1));
    REJECT(arena_pin(a, child, DMA));
    REJECT(arena_return(a, first, STORAGE));
    assert(arena_return(a, first, DMA));
    REJECT(arena_return(a, first, DMA));
    REJECT(arena_open(a, 0, 1, 1));
    assert(*held == 42 && a->count == 4);
    assert(arena_return(a, second, DMA) && a->count == 3);
    ArenaId fresh = arena_open(a, 0, 8, 1);
    assert(fresh && fresh != opening && a->base[0] == 0);
    ArenaId ticket = arena_pin(a, fresh, DMA);
    assert(ticket && ticket != second);
    REJECT(arena_return(a, second, DMA));
    REJECT(arena_close(a, opening));
    REJECT(arena_pin(a, opening, DMA));
    REJECT(arena_at(a, opening, 0, 1));
    assert(arena_return(a, save, STORAGE) && a->count == 2);
    assert(arena_close(a, fresh) && a->count == 2);
    assert(arena_return(a, ticket, DMA) && a->count == 1);
    step(a, other);
    assert(arena_close(a, other) && !a->count && !a->pending);
}

static void exhaustion(void)
{
    Arena *a = start(0);
    ArenaId root = arena_open(a, 0, 0, 8), leaf = root;
    assert(root);
    REJECT(arena_at(a, root, 0, 1));
    for (unsigned i = 1; i < OWNERS; i++) {
        leaf = arena_open(a, leaf, 0, 1);
        assert(leaf);
    }
    REJECT(arena_open(a, leaf, 0, 1));
    REJECT(arena_pin(a, leaf, 0));
    ArenaId tickets[PINS];
    for (unsigned i = 0; i < PINS; i++) {
        tickets[i] = arena_pin(a, leaf, DMA);
        assert(tickets[i]);
    }
    REJECT(arena_pin(a, root, STORAGE));
    assert(arena_close(a, leaf) && arena_close(a, root));
    for (unsigned i = 0; i < PINS; i++) {
        assert(a->count == OWNERS);
        assert(arena_return(a, tickets[i], DMA));
    }
    assert(!a->count);
    a->last = UINT32_MAX - 2;
    root = arena_open(a, 0, 0, 1);
    assert(root == UINT32_MAX - 1);
    assert(arena_pin(a, root, DMA) == UINT32_MAX);
    REJECT(arena_open(a, 0, 0, 1));
    REJECT(arena_pin(a, root, DMA));
    assert(arena_close(a, root) && arena_return(a, UINT32_MAX, DMA));
    REJECT(arena_open(a, 0, 0, 1));
}

static unsigned random_below(unsigned n)
{
    static uint32_t state = 17;
    state = state * 1664525u + 1013904223u;
    return (state >> 8) % n;
}

/* Independent byte map: brute-force the highest fit after arbitrary frees. */
static void churn(void)
{
    Arena *a = start(BYTES);
    struct { ArenaId id; unsigned at, size; } live[OWNERS] = {{0}};
    unsigned char map[BYTES] = {0};
    for (unsigned turn = 0; turn < 20000; turn++) {
        unsigned k = random_below(OWNERS);
        if (live[k].id) {
            assert(arena_close(a, live[k].id));
            memset(map + live[k].at, 0, live[k].size);
            live[k].id = 0;
        } else {
            unsigned size = 1 + random_below(63), align = 1u << random_below(7);
            int at = BYTES - (int)size;
            for (; at >= 0; at--) {
                if ((uintptr_t)(a->base + at) % align) continue;
                unsigned j = 0;
                while (j < size && !map[at + j]) j++;
                if (j == size) break;
            }
            if (at < 0) {
                REJECT(arena_open(a, 0, size, align));
                continue;
            }
            live[k].id = arena_open(a, 0, size, align);
            live[k].at = at;
            live[k].size = size;
            unsigned char *p = arena_at(a, live[k].id, 0, size);
            assert(p == a->base + at);
            for (unsigned j = 0; j < size; j++) assert(!p[j]);
            memset(p, k + 1, size);
            memset(map + at, k + 1, size);
        }
        for (unsigned j = 0; j < BYTES; j++)
            if (map[j]) assert(a->base[j] == map[j]);
        assert(fixture.bytes[0] == 0xab && fixture.bytes[BYTES + 1] == 0xab);
    }
}

int main(void)
{
    bounds();
    cancellation();
    exhaustion();
    churn();
    puts("arena: ok");
    return 0;
}
