#if defined(G1_FORTH) && G1_FORTH
#include "artforth.h"

#ifdef ART_STANDALONE
#define ART_LOCALS 256
#define ART_SCRATCH 256
#define ART_DATA 32
#define ART_RETURN 32
#elif !defined(G1_TYPED_FRAMES)
#include "forth/limits.inc"
#endif

/* See tools/artforth.py. All multi-byte operands are little endian. */
enum {
    STOP, RET, CALL, BR, BZ, BYTE, SHORT, HIGH, LONG, GET, SET, GLOBAL, SCRATCH, VIS, OFFSET, INDEX,
    LOAD, STORE, LOADB, STOREB, LOADS, LOADP, STOREP, DUP, DROP, SWAP, OVER,
    FADD, FSUB, FMUL, FDIV, FNEG, FLT, FGT, FLE, FGE, FEQ, FNE, I2F, U2F, F2I, F2U,
    ADD, SUB, MUL, DIV, MOD, UDIV, UMOD, NEG, LT, GT, LE, GE, EQ, NE, ULT, UGT,
    ZERO, AND, OR, XOR, SHL, SHR,
    INDEX4, INDEX1, LOAD4, LOAD1, MULADD, MULSUB, FIELD, INC,
    ADDRESS, LOADH, STOREH, NIL, WIDE_NATIVE, OFFSET8, FIELD8,
    LOCAL_GET = 79, LOCAL_SET = 120, GLOBAL_GET = 144, SMALL_LIT = 160, NATIVE = 174, LITERAL = 194,
    BR8 = 254, BZ8
};

/* Exact bit patterns; see LITERALS in tools/artforth.py. */
static const uint32_t literals[] = {
    0x3f800000, 0x3f000000, 0x3f666666, 0x3f99999a, 0x40000000, 0x3f19999a,
    0x3ecccccd, 0x3fcccccd, 0x40800000, 0x40400000, 0x3e99999a, 0x40a00000,
    0x3f4ccccd, 0x41000000, 0x40e00000, 0x3f333333, 0x40c00000, 0x3fc00000,
    0x43160000, 0x3f59999a, 0x3e4ccccd, 0x43620000, 0x42c40000, 0x41100000,
    0x41c00000, 0x3fb33333, 0x400ccccd, 0x3f0ccccd, 0x41300000, 0x41f00000,
    0x41400000, 0x40200000, 0x3fa66666, 0x41200000, 0x3dcccccd, 0x3e800000,
    0x3f400000, 0x41880000, 0x3eb33333, 0x40266666, 0x41d00000, 0x000000ff,
    0x3ca3d70a, 0x3ee66666, 0x3cf5c28f, 0x41600000, 0x434f0000, 0x3fe66666,
    0x42a40000, 0x41700000, 0x41a00000, 0x4059999a, 0x41800000, 0x3f733333,
    0x3ebd70a4, 0x43700000, 0x43300000, 0x434d0000, 0x42b80000, 0x3df5c28f,
};

#ifdef G1_TYPED_FRAMES
ArtFrames art_frames;
#else
static struct {
    ArtCell local[ART_LOCALS], data[ART_DATA];
    f32 scratch[ART_SCRATCH];
    const uint8_t *ret[ART_RETURN];
} vm;
#endif

static unsigned half(const uint8_t *p) {
    return p[0] | ((unsigned)p[1] << 8);
}

#ifdef G1_APP_HOST
static int execute_host(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native,
                        ArtCell *local, ArtCell *s, const uint8_t **r, f32 *scratch,
                        unsigned *fuel, const unsigned *fault) {
    ArtCell *data = s;
    const uint8_t **ret = r;
#else
static void execute(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native,
                    ArtCell *local, ArtCell *s, const uint8_t **r, f32 *scratch) {
#endif
    const uint8_t *pc = code;
    ArtCell tmp;
#if defined(G1_SLICES) && !defined(ART_STANDALONE)
    unsigned loops = 0;
#endif
    for (;;) {
#ifdef G1_APP_HOST
        if (fuel) {
            if (!*fuel) return 0;
            --*fuel;
        }
#endif
        unsigned op = *pc++;
        if (op >= LITERAL) {
            if (op < BR8) {
                (s++)->u = literals[op - LITERAL];
            } else {
                int delta = (int8_t)*pc++;
#if defined(G1_SLICES) && !defined(ART_STANDALONE)
                if (delta < 0 && scratch && !(++loops & 31)) G_POLL();
#endif
                if (op == BR8 || !(--s)->u) pc += delta;
            }
        } else if (op >= NATIVE) {
            op -= NATIVE;
        invoke:
            s -= op >> 1;
            native(*pc++, s);
#ifdef G1_APP_HOST
            if (fault && *fault) return 0;
#endif
            s += op & 1;
        } else if (op >= SMALL_LIT) {
            (s++)->u = op - 161u;
        } else if (op >= GLOBAL_GET) {
            (s++)->p = globals[op - GLOBAL_GET];
        } else if (op >= LOCAL_SET) {
            local[op - LOCAL_SET] = *--s;
        } else if (op >= LOCAL_GET) {
            *s++ = local[op - LOCAL_GET];
        } else switch (op) {
#ifdef G1_APP_HOST
        case STOP: return !fuel || (s == data && r == ret);
#else
        case STOP: return;
#endif
        case WIDE_NATIVE: op = *pc++; goto invoke;
        case RET: pc = *--r; break;
        case CALL: *r++ = pc + 2; pc = code + half(pc); break;
        case BR:
#if defined(G1_SLICES) && !defined(ART_STANDALONE)
            if (code + half(pc) < pc && scratch && !(++loops & 31)) G_POLL();
#endif
            pc = code + half(pc); break;
        case BZ: pc = (--s)->u ? pc + 2 : code + half(pc); break;
        case BYTE: (s++)->u = *pc++; break;
        case SHORT: (s++)->u = half(pc); pc += 2; break;
        case HIGH: (s++)->u = half(pc) << 16; pc += 2; break;
        case LONG: (s++)->u = half(pc) | (half(pc + 2) << 16); pc += 4; break;
        case GET: *s++ = local[*pc++]; break;
        case SET: local[*pc++] = *--s; break;
        case GLOBAL: (s++)->p = globals[*pc++]; break;
        case SCRATCH: (s++)->p = scratch + *pc++; break;
        case VIS: (s++)->p = (void *)vis; break;
        case NIL: (s++)->p = NULL; break;
        case ADDRESS: (s++)->p = &local[*pc++]; break;
        case LOADH: s[-1].i = *(const int16_t *)s[-1].p; break;
        case STOREH: s -= 2; *(int16_t *)s->p = (int16_t)s[1].i; break;
        case OFFSET: s[-1].p = (unsigned char *)s[-1].p + half(pc); pc += 2; break;
        case OFFSET8: s[-1].p = (unsigned char *)s[-1].p + *pc++; break;
        case FIELD8: s[-1].p = (unsigned char *)s[-1].p + *pc++; goto load32;
        case FIELD: s[-1].p = (unsigned char *)s[-1].p + half(pc); pc += 2; goto load32;
        case INDEX4: case LOAD4:
            --s;
            s[-1].p = (unsigned char *)s[-1].p + (ptrdiff_t)s->i * 4;
            if (op == LOAD4) goto load32;
            break;
        case INDEX1: case LOAD1:
            --s;
            s[-1].p = (unsigned char *)s[-1].p + s->i;
            if (op == LOAD1) goto load8;
            break;
        case INDEX:
            --s;
            s[-1].p = (unsigned char *)s[-1].p + (ptrdiff_t)s->i * *pc++;
            break;
        /* Constant-size builtins handle unaligned data and aliased f32/int
         * objects without requiring a hosted string.h. */
        case LOAD: load32: __builtin_memcpy(&s[-1].u, s[-1].p, sizeof(uint32_t)); break;
        case STORE: s -= 2; __builtin_memcpy(s->p, &s[1].u, sizeof(uint32_t)); break;
        case LOADB: load8: s[-1].u = *(unsigned char *)s[-1].p; break;
        case LOADS: s[-1].i = (int8_t)*(unsigned char *)s[-1].p; break;
        case STOREB: s -= 2; *(unsigned char *)s->p = (unsigned char)s[1].u; break;
        case LOADP: __builtin_memcpy(&s[-1].p, s[-1].p, sizeof(void *)); break;
        case STOREP: s -= 2; __builtin_memcpy(s->p, &s[1].p, sizeof(void *)); break;
        case DUP: *s = s[-1]; ++s; break;
        case DROP: --s; break;
        case SWAP: tmp = s[-2]; s[-2] = s[-1]; s[-1] = tmp; break;
        case OVER: *s = s[-2]; ++s; break;
        case FNEG: s[-1].f = -s[-1].f; break;
        case I2F: s[-1].f = (f32)s[-1].i; break;
        case U2F: s[-1].f = (f32)s[-1].u; break;
        case F2I: s[-1].i = (int32_t)s[-1].f; break;
        case F2U: s[-1].u = (uint32_t)s[-1].f; break;
        case NEG: s[-1].u = 0u - s[-1].u; break;
        case ZERO: s[-1].i = !s[-1].u; break;
        case INC: ++s[-1].u; break;
        /* Dispatch fusion only: keep the f32 product rounded before +/- . */
        case MULADD: case MULSUB:
            s -= 2;
            tmp.f = s[0].f * s[1].f;
            s[-1].f = op == MULADD ? s[-1].f + tmp.f : s[-1].f - tmp.f;
            break;
#define BIN(name, out, in, oper) case name: --s; s[-1].out = s[-1].in oper s->in; break
        BIN(FADD, f, f, +);
        BIN(FSUB, f, f, -);
        BIN(FMUL, f, f, *);
        BIN(FDIV, f, f, /);
        BIN(FLT, i, f, <);
        BIN(FGT, i, f, >);
        BIN(FLE, i, f, <=);
        BIN(FGE, i, f, >=);
        BIN(FEQ, i, f, ==);
        BIN(FNE, i, f, !=);
        BIN(ADD, u, u, +);
        BIN(SUB, u, u, -);
        BIN(MUL, u, u, *);
        BIN(DIV, i, i, /);
        BIN(MOD, i, i, %);
        BIN(UDIV, u, u, /);
        BIN(UMOD, u, u, %);
        BIN(LT, i, i, <);
        BIN(GT, i, i, >);
        BIN(LE, i, i, <=);
        BIN(GE, i, i, >=);
        BIN(EQ, i, u, ==);
        BIN(NE, i, u, !=);
        BIN(ULT, i, u, <);
        BIN(UGT, i, u, >);
        BIN(AND, u, u, &);
        BIN(OR, u, u, |);
        BIN(XOR, u, u, ^);
        BIN(SHL, u, u, <<);
        BIN(SHR, u, u, >>);
#undef BIN
        }
    }
}

#ifdef G1_APP_HOST
static void execute(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native,
                    ArtCell *local, ArtCell *s, const uint8_t **r, f32 *scratch) {
    execute_host(code, vis, globals, native, local, s, r, scratch, NULL, NULL);
}

int control_run(const uint8_t *code, ArtNative native, ArtCell *data,
                const uint8_t **ret, unsigned *fuel, const unsigned *fault) {
    if (*fault) return 0;
    return execute_host(code, NULL, NULL, native, NULL, data, ret, NULL, fuel, fault);
}
#endif

#ifdef G1_TYPED_FRAMES
void art_execute(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native,
                 ArtCell *local, ArtCell *data, const uint8_t **ret, f32 *scratch) {
    execute(code, vis, globals, native, local, data, ret, scratch);
}
#else
void art_run(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native) {
    execute(code, vis, globals, native, vm.local, vm.data, vm.ret, vm.scratch);
}
#endif

void panel_run(const uint8_t *code, void *const *globals, ArtNative native,
               ArtCell *local, ArtCell *data, const uint8_t **ret) {
    execute(code, NULL, globals, native, local, data, ret, NULL);
}
#endif
