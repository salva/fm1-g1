#ifndef G1_ARENA_H
#define G1_ARENA_H

#include <stdint.h>
#include <stddef.h>
#if !G1_CTL_VM
#include <string.h>
#endif

/* Control only. Initialize once per token lifetime with disjoint, persistent
 * storage. Tokens are opaque within this arena; zero means failure/no parent.
 * Ledger entries move, grants never do. No callbacks or waits during edits. */
typedef uint32_t ArenaId;

typedef struct {
    size_t at, size;
    ArenaId id, parent;
    unsigned children, pins, closing;
} ArenaGrant;

typedef struct {
    ArenaId id, owner;
    unsigned fence;
} ArenaPin;

typedef struct {
    unsigned char *base;
    size_t size;
    ArenaGrant *grants;
    ArenaPin *pins;
    unsigned capacity, pin_capacity, count, pending;
    ArenaId last;
} Arena;

static inline int arena_init(Arena *a, void *base, size_t size,
                             ArenaGrant *grants, unsigned capacity,
                             ArenaPin *pins, unsigned pin_capacity)
{
    if (!a || !base || size > UINTPTR_MAX - (uintptr_t)base ||
        !grants || !capacity || (!pins && pin_capacity)) return 0;
    *a = (Arena){ .base = base, .size = size, .grants = grants, .pins = pins,
                  .capacity = capacity, .pin_capacity = pin_capacity };
    return 1;
}

static inline ArenaGrant *arena_find(Arena *a, ArenaId id)
{
    for (unsigned i = 0; i < a->count; i++)
        if (a->grants[i].id == id) return &a->grants[i];
    return NULL;
}

/* Grant the complete sealed layout before running initialization. On failure
 * of that code, close its handle just as for cancellation or a VM trap.
 * Descending address order, then stateless grants (no interval). */
static inline ArenaId arena_open(Arena *a, ArenaId parent, size_t size, size_t align)
{
    ArenaGrant *p = arena_find(a, parent);
    if ((parent && (!p || p->closing)) || !align || (align & (align - 1)) ||
        a->count == a->capacity || a->last == UINT32_MAX) return 0;

    ArenaGrant *g = a->grants;
    unsigned i = a->count;
    size_t at = 0;
    if (size) {
        size_t top = a->size;
        for (i = 0; ; i++) {
            if (size > top) return 0;
            at = top - size;
            size_t pad = ((uintptr_t)a->base + at) & (align - 1);
            if (pad > at) return 0;
            at -= pad;
            if (i == a->count || at >= g[i].at + g[i].size) break;
            top = g[i].at;
        }
    }
    if (p) p->children++;
    for (unsigned j = a->count; j > i; --j) g[j] = g[j-1];
    g[i] = (ArenaGrant){ .at = at, .size = size, .id = ++a->last, .parent = parent };
    a->count++;
    if (size) memset(a->base + at, 0, size);
    return g[i].id;
}

/* Immediate native access only. To retain this slice across a handoff or
 * close, first acquire a pin on the same owner and keep it until fenced. */
static inline void *arena_at(Arena *a, ArenaId id, size_t offset, size_t size)
{
    ArenaGrant *g = arena_find(a, id);
    if (!g || g->closing || !size || offset > g->size || size > g->size - offset)
        return NULL;
    return a->base + g->at + offset;
}

/* Nonzero fence names the completion/cancellation path, not the individual
 * borrow. Each borrow gets its own single-use return ticket. */
static inline ArenaId arena_pin(Arena *a, ArenaId owner, unsigned fence)
{
    ArenaGrant *g = arena_find(a, owner);
    if (!g || g->closing || !fence || a->pending == a->pin_capacity ||
        a->last == UINT32_MAX) return 0;
    g->pins++;
    a->pins[a->pending++] = (ArenaPin){ ++a->last, owner, fence };
    return a->last;
}

/* Every productive pass removes at least one grant. Children keep their
 * parents present even when the parent has no pins of its own. */
static inline void arena_drain(Arena *a)
{
    unsigned before;
    do {
        before = a->count;
        for (unsigned i = a->count; i; i--) {
            ArenaGrant *g = &a->grants[i - 1];
            if (!g->closing || g->pins || g->children) continue;
            if (g->parent) arena_find(a, g->parent)->children--;
            for (unsigned j = i; j < a->count; ++j) a->grants[j-1] = a->grants[j];
            a->count--;
        }
    } while (before != a->count);
}

/* Use closing itself as the work list: 1 queued, 2 propagated. Each grant
 * queues at most once (only a new grant can acquire a parent). */
static inline int arena_close(Arena *a, ArenaId id)
{
    ArenaGrant *g = arena_find(a, id);
    if (!g || g->closing) return 0;
    g->closing = 1;
    for (;;) {
        unsigned i = 0;
        while (i < a->count && a->grants[i].closing != 1) i++;
        if (i == a->count) break;
        g = &a->grants[i];
        g->closing = 2;
        for (i = 0; i < a->count; i++)
            if (!a->grants[i].closing && a->grants[i].parent == g->id)
                a->grants[i].closing = 1;
    }
    arena_drain(a);
    return 1;
}

static inline int arena_return(Arena *a, ArenaId ticket, unsigned fence)
{
    for (unsigned i = 0; i < a->pending; i++) {
        ArenaPin p = a->pins[i];
        if (p.id != ticket || p.fence != fence) continue;
        arena_find(a, p.owner)->pins--;
        a->pins[i] = a->pins[--a->pending];
        arena_drain(a);
        return 1;
    }
    return 0;
}

#endif
