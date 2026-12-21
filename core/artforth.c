#if defined(G1_FORTH) && G1_FORTH
#include "artforth.h"

/* See tools/artforth.py. All multi-byte operands are little endian. */
enum {
    STOP, RET, CALL, BR, BZ, BYTE, SHORT, HIGH, LONG, GET, SET, GLOBAL, SCRATCH, VIS, OFFSET, INDEX,
    LOAD, STORE, LOADB, STOREB, LOADS, LOADP, STOREP, DUP, DROP, SWAP, OVER,
    FADD, FSUB, FMUL, FDIV, FNEG, FLT, FGT, FLE, FGE, FEQ, FNE, I2F, U2F, F2I, F2U,
    ADD, SUB, MUL, DIV, MOD, UDIV, UMOD, NEG, LT, GT, LE, GE, EQ, NE, ULT, UGT,
    ZERO, AND, OR, XOR, SHL, SHR,
    LOCAL_GET = 64, LOCAL_SET = 112, GLOBAL_GET = 144, SMALL_LIT = 160, NATIVE = 176
};

static struct {
    ArtCell local[256], data[32];
    f32 scratch[256];
    const uint8_t *ret[32];
} vm;

static unsigned half(const uint8_t *p) {
    return p[0] | ((unsigned)p[1] << 8);
}

void art_run(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native) {
    const uint8_t *pc = code;
    const uint8_t **r = vm.ret;
    ArtCell *s = vm.data, tmp;
    for (;;) {
        unsigned op = *pc++;
        if (op >= NATIVE) {
            op -= NATIVE;
            s -= op >> 1;
            native(*pc++, s);
            s += op & 1;
        } else if (op >= SMALL_LIT) {
            (s++)->u = op == 175 ? 0x3f800000u : op == 174 ? 0x3f000000u : op - 161u;
        } else if (op >= GLOBAL_GET) {
            (s++)->p = globals[op - GLOBAL_GET];
        } else if (op >= LOCAL_SET) {
            vm.local[op - LOCAL_SET] = *--s;
        } else if (op >= LOCAL_GET) {
            *s++ = vm.local[op - LOCAL_GET];
        } else switch (op) {
        case STOP: return;
        case RET: pc = *--r; break;
        case CALL: *r++ = pc + 2; pc = code + half(pc); break;
        case BR: pc = code + half(pc); break;
        case BZ: pc = (--s)->u ? pc + 2 : code + half(pc); break;
        case BYTE: (s++)->u = *pc++; break;
        case SHORT: (s++)->u = half(pc); pc += 2; break;
        case HIGH: (s++)->u = half(pc) << 16; pc += 2; break;
        case LONG: (s++)->u = half(pc) | (half(pc + 2) << 16); pc += 4; break;
        case GET: *s++ = vm.local[*pc++]; break;
        case SET: vm.local[*pc++] = *--s; break;
        case GLOBAL: (s++)->p = globals[*pc++]; break;
        case SCRATCH: (s++)->p = vm.scratch + *pc++; break;
        case VIS: (s++)->p = (void *)vis; break;
        case OFFSET: s[-1].p = (unsigned char *)s[-1].p + half(pc); pc += 2; break;
        case INDEX:
            --s;
            s[-1].p = (unsigned char *)s[-1].p + (ptrdiff_t)s->i * *pc++;
            break;
        /* Constant-size builtins handle unaligned data and aliased f32/int
         * objects without requiring a hosted string.h. */
        case LOAD: __builtin_memcpy(&s[-1].u, s[-1].p, sizeof(uint32_t)); break;
        case STORE: s -= 2; __builtin_memcpy(s->p, &s[1].u, sizeof(uint32_t)); break;
        case LOADB: s[-1].u = *(unsigned char *)s[-1].p; break;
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
#endif
