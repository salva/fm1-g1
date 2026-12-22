/* Host only. tests/artbench.py runs the same score in two separate processes.
 * "trace" emits length-framed binary records; "time" measures draw only. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../core/internal.h"

enum { FRAMES = ART_FRAMES };
static uint16_t panel[FB_W * FB_H];
static f32 scope[SCOPE_N];
static uint32_t ms, rng;
static Vis v;

/* GNU ld wraps external calls from the instruments and VM builtins. Keep
 * the real event queue and VM in the path, including during timing runs. */
static int cue, posts, entries;
void __real_eng_post(int type, int a);
void __wrap_eng_post(int type, int a)
{
    if (type == EV_CUE) {
        posts++;
        cue = a;
    }
    __real_eng_post(type, a);
}

#if EXPECT_VM
#include "../core/artforth.h"
void __real_art_execute(const uint8_t *, const Vis *, void *const *, ArtNative,
                        ArtCell *, ArtCell *, const uint8_t **, f32 *);
void __wrap_art_execute(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native,
                        ArtCell *local, ArtCell *data, const uint8_t **ret, f32 *scratch)
{
    entries++;
    __real_art_execute(code, vis, globals, native, local, data, ret, scratch);
}
#endif

static void strike(int note, int vel, int seq)
{
    VVoice *p = &v.v[v.notes % NVOICE];
    *p = (VVoice){.on = 1, .gate = 1, .note = note, .vel = vel, .seq = seq,
                  .serial = ++v.notes, .pitch = note, .env = vel / 127.0f};
    v.last_pitch = note;
    if (!seq) {
        v.hand++;
        v.hand_pitch = note;
    }
}

static void advance(int f, int a, int count)
{
    static const int step[] = {16, 17, 16, 33, 12, 20, 1, 50};
    int dt = step[f % 8];
    ms += dt;
    v.dt = dt * 0.001f;
    v.t += v.dt;
    v.fresh = f == 0;
    if (!f) {
        memset(&g_art, 0, sizeof g_art);
        v.enter = 0;
        v.algo = v.algo_prev = a;
        v.algo_t = 1;
    } else if (f == 64) {
        v.algo_prev = a;
        v.algo = (a + 1) % count;
        v.algo_t = 0;
    }
    v.algo_t = sat(v.algo_t + v.dt / 0.4f);
    v.beat = fractf(v.beat + 2.3f * v.dt);
    v.lfo = sin_turns(v.t * 0.7f);
    for (int i = 0; i < 4; i++) {
        int phase = (f * (i + 1) + 17 * i + a * 11) % 128;
        v.k[i] = abs(phase - 64) / 64.0f;
    }
    for (int i = 0; i < NVOICE; i++) {
        VVoice *p = &v.v[i];
        if (!p->on) continue;
        p->age += v.dt;
        p->gate = p->age < 0.08f + 0.03f * i;
        p->env *= p->gate ? 0.97f : 0.7f;
        p->on = p->env > 0.005f;
        p->pitch = p->note + v.lfo * 0.55f;
    }
    /* Quiet entry, repeated hand notes, sequenced chords, chromatic run,
     * a burst of hard hits across the kit during the crossfade, then decay. */
    /* Extended trace: repeat after >3 s idle so the pot must rearm. */
    if (((f >= 4 && f < 32) || (f >= 300 && f < 328)) && !(f % 2))
        strike(60, 90, 0);
    if (f == 33 || f == 44) {
        strike(43, 1, 1);
        strike(67, 80, 1);
        strike(88, 127, 1);
    }
    if (f >= 48 && f < 64)
        strike(f, 7 * (f - 47), f & 1);
    if (f >= 64 && f < 88)
        for (int j = 0; j < 3; j++)
            strike(48 + ((f - 64) * 3 + j) % 36, 127, 0);
    v.level = 0;
    for (int i = 0; i < NVOICE; i++)
        if (v.v[i].on) v.level += v.v[i].env / NVOICE;
    v.scope_pos = (v.scope_pos + 97) % SCOPE_N;
    for (int i = 0; i < SCOPE_N; i++)
        scope[(v.scope_pos + i) % SCOPE_N] = v.level * sin_turns(v.t + i / 48.0f);
}

static void blit(int x, int y, int w, int h)
{
    const uint8_t *pixels = h1_panel();
    const uint16_t *pal = h1_panel_palette();
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) {
            unsigned pos = j * FB_W + i;
            panel[pos] = pal[h1_pixel(pixels, pos)];
        }
}

static uint64_t cpu_ns(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t)) {
        perror("clock_gettime");
        exit(1);
    }
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static void emit(const void *p, size_t n)
{
    if (fwrite(p, 1, n, stdout) != n) exit(1);
}

static int trace(const InstDef *in, int a, int f, int original_art)
{
    const uint8_t *pixels = h1_panel();
    const uint16_t *pal = h1_panel_palette();
    int lit = 0;
    /* Exact equality of indices and palette implies exact equality of visible
     * RGB565 only if the incremental panel actually matches that expansion. */
    for (unsigned i = 0; i < FB_W * FB_H; i++) {
        uint16_t rgb = pal[h1_pixel(pixels, i)];
        if (panel[i] != rgb) {
            fprintf(stderr, "%s start=%d frame=%d panel (%u,%u): %04x != %04x\n",
                    in->name, a, f, i % FB_W, i / FB_W, panel[i], rgb);
            exit(1);
        }
        lit += rgb != 0;
    }
    /* Include unused storage to catch stray writes. Normalize only the
     * active type's padding, never the live workspace or its history. */
    Art art;
    memcpy(&art, &g_art, sizeof art);
    /* Different sampling grids cannot share a field image. Compare the
     * full scratch grid in the same-geometry native vs VM pass, and the
     * blobs and all other state in both passes. */
    if (original_art && in == &inst_lava)
        memset(art.lava.field, 0, sizeof art.lava.field);
#define PAD(array, type, last, end) do { \
    size_t begin = offsetof(type, last) + sizeof(array[0].last); \
    for (int i = 0; i < ART_COUNT(array); i++) \
        memset((uint8_t *)&array[i] + begin, 0, (end) - begin); \
} while (0)
    if (in == &inst_bard) PAD(art.bard, Neume, voice, offsetof(Neume, serial));
    if (in == &inst_tilt) PAD(art.tilt.ball, Ball, drawn, sizeof(Ball));
    if (in == &inst_koi) PAD(art.koi.fish, Fish, chase, sizeof(Fish));
    if (in == &inst_orbit) PAD(art.orbit.fly, OrbitFly, kind, sizeof(OrbitFly));
    if (in == &inst_turbo) PAD(art.turbo, TurboObject, lit, offsetof(TurboObject, seed));
#undef PAD
    printf("%s %d %d %d %d %d %d %zu %d\n", in->name, a, f, v.algo,
           FB_W, H1_FB_BYTES, H1_PALETTE_SIZE, sizeof art, cue);
    emit(pixels, H1_FB_BYTES);
    emit(pal, H1_PALETTE_SIZE * sizeof *pal);
    emit(&rng, sizeof rng);
    emit(&art, sizeof art);
    return lit != 0;
}

static int instrument_cue(const InstDef *in)
{
    if (in == &inst_cozy) return CUE_COZY;
    if (in == &inst_tilt) return CUE_TILT;
    if (in == &inst_koi) return CUE_KOI;
    if (in == &inst_pip) return CUE_PIP;
    if (in == &inst_turbo) return CUE_TURBO;
    if (in == &inst_orbit) return CUE_ORBIT;
    if (in == &inst_haunt) return CUE_HAUNT;
    return -1;
}

int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3) return 2;
    int original_art = !strcmp(argv[1], "original-art");
    if (!original_art && strcmp(argv[1], "time") && strcmp(argv[1], "trace")) return 2;
    int timing = !strcmp(argv[1], "time");
    h1_init(44100);
    for (int i = 0; i < NINST; i++) {
        const InstDef *in = insts[i];
        if (argc == 3 && strcmp(argv[2], in->name)) continue;
        st.inst = i;
        rng = 0x9e3779b9u;
        v = (Vis){.rng = &rng, .scope = scope};
        int expected = instrument_cue(in);
        for (int a = 0; a < NALGOS(i); a++) {
            int cues = 0, visible = 0;
            uint64_t elapsed[FRAMES];
            for (int f = 0; f < FRAMES; f++) {
                advance(f, a, NALGOS(i));
                st.ip[i].algo = v.algo;
                /* Let UI prepare the real palette and pending frame, with
                 * its own art disabled. Replace the still and HUD entirely. */
                opt[OPT_ANIM] = 1;
                h1_frame(ms);
                opt[OPT_ANIM] = 0;
                GFrame *frame = g_draw;
                /* As in ui.c, clear pixels each draw. Trails live in g_art,
                 * reset only at fresh entry, not at the frame-64 change. */
                g_clear();
                g_mode(G_MAX);
                g_origin(0, 0);
                g_dim(0.3f + 0.7f * smooth01((v.enter + v.dt - 0.55f) / 0.4f));
                entries = posts = 0;
                cue = -1;
                uint64_t start = timing ? cpu_ns() : 0;
                in->draw(&v);
                if (timing) elapsed[f] = cpu_ns() - start;
                if (entries != EXPECT_VM) {
                    fprintf(stderr, "%s start=%d frame=%d: art_run entries=%d expected=%d\n",
                            in->name, a, f, entries, EXPECT_VM);
                    return 1;
                }
                if (posts && (posts != 1 || expected < 0 || cue != expected)) {
                    fprintf(stderr, "%s start=%d frame=%d: %d EV_CUE posts, last=%d expected=%d\n",
                            in->name, a, f, posts, cue, expected);
                    return 1;
                }
                cues += posts;
                g_dim(1);
                g_mode(G_MAX);
                g_origin(0, 0);
                v.enter += v.dt;
                h1_present(blit);
                if (g_previous != frame || h1_present_left()) return 2;
                if (!timing) visible += trace(in, a, f, original_art);
            }
            if (!timing && !visible) {
                fprintf(stderr, "%s start=%d: entire score blank\n", in->name, a);
                return 1;
            }
            int wanted = (expected >= 0 && in != &inst_orbit && in != &inst_haunt)
                         + (FRAMES > 128 && in == &inst_cozy);
            if (cues != wanted) {
                fprintf(stderr, "%s start=%d: got %d posts of cue %d, expected %d\n",
                        in->name, a, cues, expected, wanted);
                return 1;
            }
            if (timing) {
                printf("%s %d", in->name, a);
                for (int f = 0; f < FRAMES; f++) printf(" %llu", (unsigned long long)elapsed[f]);
                putchar('\n');
            }
        }
    }
    return fflush(stdout) != 0;
}
