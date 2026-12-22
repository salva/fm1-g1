/* Only the foreground instrument draw owns this storage. Keep tables used by
 * sound and state that must survive a change of instrument outside it. */
#pragma once

typedef struct Neume {
    uint8_t staff, live, down, tied, voice;
    uint32_t serial;
    f32 x, y, born, gone;
} Neume;
typedef struct Shape {
    f32 x, y, sz, rot, vx, vy, vs, vr;
    f32 e, pop, popv, ring, fall, fallv;
} Shape;
typedef struct Ghost { f32 x, y, home, grow, a, fray, toll; } Ghost;
typedef struct Col { int16_t y[NVOICE]; uint8_t w[NVOICE], id[NVOICE]; } Col;
typedef struct Fish {
    f32 j[9][2];                 /* spine, head first */
    f32 hx, hy;
    f32 sp, tx, ty, ph, ex, wait, fa;
    f32 tr[6][2];                /* tail history */
    f32 tr_t;
    uint8_t tr_i, chase;
} Fish;
typedef struct Rip { f32 x, y, age, hard; } Rip;
typedef struct Ball {
    f32 x, y, vx, vy, z, vz;
    f32 tx[3], ty[3];
    uint8_t on, drawn;
} Ball;
typedef struct ArtSpark { f32 x, y, age; } ArtSpark;
typedef struct ArtParticle { f32 x, y, vx, vy, life; } ArtParticle;
typedef struct LavaBlob { f32 x, y, vy, r, s, pop, popv; } LavaBlob;
typedef struct UrchinEcho { f32 s, life, rot; } UrchinEcho;
typedef struct OrbitStar { f32 x, y, z; } OrbitStar;
typedef struct OrbitFly { f32 ang, z, rot, rotv, seed; uint8_t on, kind; } OrbitFly;
typedef struct PlunkRing { f32 x, y, t; } PlunkRing;
typedef struct TurboObject { f32 z; int8_t side; uint8_t lit; f32 seed; } TurboObject;
typedef struct TwangString { f32 amp, e[4], ev[4]; } TwangString;

#define BED_WORDS ((FB_W + 31) / 32)
typedef union Art {
    struct {
        uint32_t bed[FB_H * BED_WORDS];
        f32 hx[385], hy[385];
    } knot;
    struct {
        f32 field[41 * 41];
        LavaBlob bl[NVOICE + 5];
    } lava;
    Col ink[124];
    struct {
        Fish fish[10];
        Rip rip[10];
        ArtSpark drop[12];
    } koi;
    struct {
        f32 rad[120], cs_tab[120][2];
        UrchinEcho echo[6];
    } urchin;
    Neume bard[54];
    Shape bonk[12];
    struct {
        f32 lit[12];
        ArtSpark fw[4];
    } cozy;
    struct { Ghost gh[NVOICE]; f32 path[11][8][2]; } haunt;
    struct {
        OrbitStar star[64];
        OrbitFly fly[7];
    } orbit;
    ArtParticle pip[28];
    struct {
        ArtParticle drop[36];
        PlunkRing ring[10];
    } plunk;
    struct { f32 bg[12][2], wxy[2 * (2 * 44 - 1)]; } tide;
    struct { Ball ball[6]; uint8_t seg[48][5]; } tilt;
    TurboObject turbo[12];
    TwangString twang[8];
} Art;

_Static_assert(sizeof(Art) <= 10760, "animation workspace exceeds pool budget");
#ifdef G1_ART_FILES
/* The native bindings require a stable base address. Only the active
 * owner's prefix is live. Its decoded file occupies the bytes immediately
 * after that prefix, never the active state itself. Size the shared region
 * by the largest real pair, not by two independent worst cases. */
#define ART_PAIR(name, size) uint8_t name[sizeof(((Art *)0)->name) + (size)];
typedef union {
    Art state;
    G1_ART_FILES(ART_PAIR)
} ArtStorage;
#undef ART_PAIR
extern ArtStorage art_storage;
#define g_art art_storage.state
void g1_art_reset(void);
const uint8_t *g1_forth_prepare(unsigned key);
#else
extern Art g_art;
#endif
#define ART_COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
