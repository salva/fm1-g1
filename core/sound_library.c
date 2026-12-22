#ifdef G1_LIBRARY
#include "sound_library.h"
#include "sound_api.h"
#include "artforth.h"

const SoundLibrary *sound_library;
const uint8_t *sound_samples, *sound_drums;
unsigned sound_count;

/* Render owns the VM and the single native window across all checkpoints.
 * Neither Control nor audio can invoke these words. */
static const Vis *frame;
static const SoundEntry *loaded;
uint32_t sound_window[512] __attribute__((aligned(32), section(".sound_code")));
void sound_code_window(unsigned size);
/* The combined allocation is bounded by the largest program and 24 cells.
 * The cells belong to the selected sound, not to the shared VM stacks. */
static struct { ArtCell cells[24]; uint8_t code[1024]; } display;
static int ready;
static const SoundGraphics graphics = {g_line, g_disc, g_ring, g_rect, g_glow};
void art_builtin(unsigned, ArtCell *);
/* SYS1 LZ tokens, independent history per file. */
static int sound_unpack(const uint8_t *p, unsigned bytes, uint8_t *out, unsigned n)
{
    unsigned i = 0, at = 0;
    while (at < n) {
        if (i == bytes) return -1;
        unsigned flags = p[i++];
        for (unsigned bit = 1; bit < 256 && at < n; bit <<= 1) {
            if (i == bytes) return -1;
            unsigned x = p[i++];
            if (!(flags & bit)) { out[at++] = x; continue; }
            if (i == bytes) return -1;
            x |= (unsigned)p[i++] << 8;
            unsigned d = 1 + (x & 4095), len = 3 + (x >> 12);
            if (d > at || len > n-at) return -1;
            while (len--) { out[at] = out[at-d]; at++; }
        }
    }
    return i != bytes;
}

unsigned sound_crc(const uint8_t *, unsigned);
static unsigned halfword(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }

/* The display index identifies the owner, not the current audio engine.
 * The table follows the XIP drum bank; no path lookup on the render path. */
const uint8_t *sound_art_file(unsigned owner)
{
    if (!sound_library || owner >= NINST) return NULL;
    const uint8_t *p = (const uint8_t *)sound_library;
    const uint8_t *e = p + sound_library->drums + 25696 + 4*owner;
    return p + halfword(e) + ((unsigned)halfword(e+2) << 16);
}

/* User displays are a strict subset of Art Forth. In particular, never
 * let a file select a pointer-taking native or specify its own stack effect. */
static int valid_display(unsigned n, int module)
{
    unsigned depth = 0, pos = 0;
    while (pos < n) {
        unsigned op = display.code[pos++];
        if (!op) return pos == n && !depth;
        if (op == 8) {
            if (n-pos < 4 || ++depth > 17) return 0;
            unsigned bits = halfword(display.code+pos) | halfword(display.code+pos+2) << 16;
            if ((bits & 0x7fffffffu) > 0x44800000u) return 0;
            pos += 4;
            continue;
        }
        if (pos == n) return 0;
        unsigned id = display.code[pos++], take, give = 0;
        if (op == 9 || op == 10) { /* GET/SET: scalar locals only, never pointers */
            if (id >= ART_COUNT(display.cells)) return 0;
            if (op == 9) { if (++depth > 17) return 0; }
            else { if (!depth) return 0; --depth; }
            continue;
        }
        if (id == 7 || id == 25) take = 4;
        else if (id == 9) take = 6;
        else if (id == 11 || id == 15) take = 5;
        else if (id == 0 || id == 8) { take = give = 1; }
        else if (id >= 64 && id < 70) { take = 0; give = 1; }
        else if (id >= 70 && id < 80 && module) take = 0;
        else return 0;
        if (op != 174 + 2*take + give || depth < take) return 0;
        depth = depth-take+give;
        if (depth > 17) return 0;
    }
    return 0;
}

void sound_mount(const uint8_t *p, unsigned available)
{
    const SoundLibrary *lib = (const SoundLibrary *)p;
    loaded = NULL;
    ready = 0;
    sound_count = 0;
    sound_samples = sound_drums = NULL;
    sound_library = NULL;
    if (available < sizeof *lib || lib->magic != 0x53463147 || lib->profile != 0x32444e53 ||
        lib->length > available || !lib->count || lib->count > 128 ||
        lib->samples != sizeof *lib + sizeof(SoundEntry)*lib->count ||
        lib->drums != lib->samples + 83276 || lib->sources < lib->drums + 25696 + 4*NINST ||
        lib->sources > lib->length || sound_crc(p, lib->length) != lib->crc) return;
    unsigned visible = 0, end = lib->drums + 25696 + 4*NINST;
    for (unsigned i = 0; i < NINST; i++) {
        const uint8_t *e = p + lib->drums + 25696 + 4*i;
        if ((halfword(e) | (unsigned)halfword(e+2) << 16) != end || end > lib->sources-4 ||
            !halfword(p+end) || !halfword(p+end+2) || halfword(p+end+2) > lib->sources-end-4) return;
        end += 4 + halfword(p+end+2);
    }
    for (unsigned i = 0; i < lib->count; i++) {
        const SoundEntry *e = &lib->entries[i];
        if (e->engine >= NINST || e->name[15] || e->listed > 1 ||
            (e->algorithm != 255 && e->algorithm >= NALGOS(e->engine)) ||
            (e->display >= NINST && e->display != 255)) return;
        for (unsigned k = 0; k < 4; k++)
            if (e->knobs[0] == 255 ? e->knobs[k] != 255 : e->knobs[k] > 100) return;
        if (e->listed && i != visible++) return;
        if (e->display == 255 && !e->program) return;
        if (e->module && (e->module < end || !e->packed || !e->program || !e->raw || e->raw > sizeof sound_window ||
            e->module > lib->sources || e->packed > lib->sources-e->module)) return;
        if (e->program) {
            if (e->program < end || e->program > lib->sources-4) return;
            const uint8_t *q = p + e->program;
            if (!halfword(q) || halfword(q) > sizeof display.code || halfword(q+2) > lib->sources-e->program-4) return;
        }
    }
    if (!visible) return;
    sound_library = lib;
    sound_samples = p + lib->samples;
    sound_drums = p + lib->drums;
    sound_count = visible;
}

static void sound_word(unsigned id, ArtCell *s)
{
    if (id < 64) {
        art_builtin(id, s);
    } else if (id < 70) {
        s->f = id == 64 ? frame->t : id == 65 ? frame->level : frame->k[id-66];
    } else if (loaded && loaded->module) {
        SoundFrame v = {frame->t, frame->level, {frame->k[0], frame->k[1], frame->k[2], frame->k[3]}};
        /* A direct flash-to-RAM branch exceeds PI32v2's displacement. */
        SoundExtension volatile call = (SoundExtension)(void *)sound_window;
        call(id-70, &graphics, &v);
    }
}

/* Only Render can retire a session, once all suspended calls have returned. */
void sound_end(void)
{
    if (!ready) return;
    if (loaded && loaded->module) sound_code_window(0);
    ready = 0;
    loaded = NULL;
    g1_art_reset();
}

/* Consume the pending selection before any yielding decode. */
void sound_begin(const SoundEntry *entry, unsigned fallback)
{
    const uint8_t *base = (const uint8_t *)sound_library;
    sound_end();
    unsigned owner = entry ? entry->display : fallback;
    if (owner < NINST && !g1_forth_prepare(SYS_FILES + 1 + owner)) return;
    if (entry && entry->program) {
        const uint8_t *q = base + entry->program;
        unsigned n = halfword(q);
        if (!n || n > sizeof display.code ||
            sound_unpack(q+4, halfword(q+2), display.code, n) || !valid_display(n, entry->module != 0)) goto fail;
        for (unsigned i = 0; i < ART_COUNT(display.cells); i++) display.cells[i].u = 0;
        if (entry->module) {
            if (sound_unpack(base+entry->module, entry->packed, (uint8_t *)sound_window, entry->raw)) goto fail;
#ifndef SOUND_TEST
            __asm__ volatile("csync\n\tssync" ::: "memory");
#endif
            sound_code_window(entry->raw);
        }
    }
    loaded = entry;
    ready = 1;
    return;
fail:
    g1_art_reset();
}

void sound_draw(const SoundEntry *entry, const Vis *v)
{
    if (!ready || loaded != entry) return;
    if (entry->display < NINST) {
        Vis copy = *v;
        if (copy.algo >= NALGOS(entry->display)) copy.algo = 0;
        if (copy.algo_prev >= NALGOS(entry->display)) copy.algo_prev = 0;
        insts[entry->display]->draw(&copy);
    }
    if (!entry->program) return;
    frame = v;
    art_execute(display.code, v, NULL, sound_word, display.cells, art_frames.custom, NULL, NULL);
    frame = NULL;
}
#endif
