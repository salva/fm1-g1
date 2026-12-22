/* CTL1. Include after control_abi.h, artcell.h and the boot scratch buffer.
 * The caller leases immutable mapped bytes until ctl_bind(NULL, 0), with
 * binding/remount serialized against execution. Never retain fs.raw. */
enum {
    CT_DUP = 64, CT_DROP, CT_SWAP, CT_OVER, CT_ADD, CT_SUB, CT_LT, CT_GT,
    CT_UGT, CT_EQ, CT_NE, CT_ZERO, CT_AND, CT_OR, CT_XOR, CT_ELAPSED,
    CT_TRUE, CT_FALSE, CT_LITERAL, CT_IF, CT_ELSE, CT_THEN,
    CT_U = 1, CT_FLAG, CT_MS, CT_TICKET, CT_TEXT,
    CT_WORDS = sizeof ctl_types / sizeof ctl_types[0], CT_LIMIT = 512
};

static const uint8_t *ctl_image;
static uint16_t ctl_offset[65]; /* last points to strings */

static const char *ctl_text(unsigned id)
{
    if (!ctl_image || id >= ctl_image[5]) return 0;
    return (const char *)(ctl_image + ctl_offset[ctl_image[4]] + 17 * id);
}

static unsigned ctl_size(uint32_t types)
{
    unsigned n = 0;
    for (; types; types >>= 3) ++n;
    return n;
}

static unsigned ctl_signature(const uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static int ctl_valid(unsigned v)
{
    if (v >> 15) return 0;
    for (; v; v >>= 3)
        if (!(v & 7) || (v & 7) > CT_TEXT) return 0;
    return 1;
}

typedef struct {
    uint16_t cost;
    uint8_t peak, depth;
} CtlSummary;

typedef struct {
    uint32_t join;
    uint16_t start, taken, target;
} CtlBranch;

/* Access scratch as bytes: no alignment or effective-type assumptions. */
#define CT_SUM(i) (fs.raw + (i) * sizeof(CtlSummary))
#define CT_ARM(i) (CT_SUM(64) + (i) * sizeof(CtlBranch))
_Static_assert(64 * sizeof(CtlSummary) + 8 * sizeof(CtlBranch) <= sizeof fs.raw, "CTL scratch");

static int ctl_bind(const uint8_t *p, unsigned n)
{
    unsigned pos = 8, turn = 10;
    ctl_image = 0;
    if (!p || n < 8 || n > 4096 || p[0] != 'C' || p[1] != 'T' || p[2] != 'L' ||
        p[3] != '1' || p[4] > 64 || p[5] > 32 || p[6] >= p[4] ||
        p[7] >= p[4] || p[6] == p[7]) return 0;
    for (unsigned i = 0; i < p[4]; ++i) {
        if (n - pos < 5) return 0;
        ctl_offset[i] = pos;
        uint32_t stack = ctl_signature(p + pos);
        unsigned out = ctl_signature(p + pos + 2), len = p[pos + 4];
        unsigned entry = i == p[6] || i == p[7];
        pos += 5;
        if (len > n - pos || !ctl_valid(stack) || !ctl_valid(out) ||
            (entry && (stack || out))) return 0;
        unsigned end = pos + len, level = 0, depth = 1, peak = ctl_size(stack);
        unsigned cost = 1; /* reserve implicit return on every path */
        while (pos < end) {
            unsigned op = p[pos++], a = stack & 7, b = stack >> 3 & 7;
            if (cost == CT_LIMIT) return 0;
            ++cost;
            if (op < 64 || (op >= 128 && op < 192)) {
                unsigned in, result;
                CtlSummary call = {0};
                if (op < 64) {
                    if (op >= CT_WORDS) return 0;
                    in = ctl_types[op][0];
                    result = ctl_types[op][1];
                } else {
                    unsigned id = op - 128;
                    if (id >= i) return 0;
                    const uint8_t *q = p + ctl_offset[id];
                    in = ctl_signature(q);
                    result = ctl_signature(q + 2);
                    __builtin_memcpy(&call, CT_SUM(id), sizeof call);
                    if (call.cost > CT_LIMIT - cost || call.depth >= 8) return 0;
                    cost += call.cost;
                    if (depth <= call.depth) depth = call.depth + 1;
                }
                unsigned bits = 3 * ctl_size(in);
                if ((stack & ((1u << bits) - 1)) != in) return 0;
                stack >>= bits;
                unsigned retained = ctl_size(stack);
                if (retained + call.peak > peak) peak = retained + call.peak;
                stack = (stack << (3 * ctl_size(result))) | result;
            } else if (op >= 192) {
                stack = stack << 3 | CT_U;
            } else if (op >= 96) {
                if (op - 96 >= p[5]) return 0;
                stack = stack << 3 | CT_TEXT;
            } else switch (op) {
            case CT_LITERAL:
                if (end - pos < 4) return 0;
                pos += 4;
                stack = stack << 3 | CT_U;
                break;
            case CT_TRUE: case CT_FALSE:
                stack = stack << 3 | CT_FLAG;
                break;
            case CT_DUP: case CT_OVER:
                if (!a || (op == CT_OVER && !b)) return 0;
                stack = stack << 3 | (op == CT_DUP ? a : b);
                break;
            case CT_DROP:
                if (!a) return 0;
                stack >>= 3;
                break;
            case CT_SWAP:
                if (!b) return 0;
                stack = (stack & ~63u) | a << 3 | b;
                break;
            case CT_ZERO:
                if (a != CT_U && a != CT_FLAG) return 0;
                stack = (stack & ~7u) | CT_FLAG;
                break;
            case CT_ADD: case CT_SUB: case CT_LT: case CT_GT: case CT_UGT:
            case CT_EQ: case CT_NE: case CT_AND: case CT_OR: case CT_XOR: case CT_ELAPSED:
                if (!a || a != b) return 0;
                if (op <= CT_UGT && a != CT_U) return 0;
                if (op == CT_ELAPSED && a != CT_MS) return 0;
                if (op >= CT_AND && op <= CT_XOR && a > CT_FLAG) return 0;
                stack = stack >> 6 << 3 | (op == CT_ELAPSED ? CT_U :
                        op >= CT_LT && op <= CT_NE ? CT_FLAG : a);
                break;
            case CT_IF: case CT_ELSE: case CT_THEN: {
                CtlBranch arm;
                if (op != CT_IF) {
                    if (!level) return 0;
                    --level;
                    __builtin_memcpy(&arm, CT_ARM(level), sizeof arm);
                }
                if (op == CT_THEN) {
                    if (arm.target != pos || arm.join != stack) return 0;
                    if (arm.taken > cost) cost = arm.taken;
                    break;
                }
                if (pos == end) return 0;
                unsigned skip = p[pos++];
                if (op == CT_IF) {
                    if (a != CT_FLAG || level == 8) return 0;
                    stack >>= 3;
                    arm.join = stack;
                    arm.start = cost;
                    arm.taken = 0;
                } else {
                    if (arm.taken || arm.target != pos) return 0;
                    /* True executes ELSE; false executes THEN. */
                    arm.taken = cost;
                    cost = arm.start;
                    uint32_t saved = stack;
                    stack = arm.join;
                    arm.join = saved;
                }
                arm.target = pos + skip;
                __builtin_memcpy(CT_ARM(level), &arm, sizeof arm);
                ++level;
                break;
            }
            default: return 0;
            }
            unsigned live = ctl_size(stack);
            if (live > peak) peak = live;
            if (peak > 8) return 0;
        }
        if (level || stack != out) return 0;
        CtlSummary summary = {cost, peak, depth};
        __builtin_memcpy(CT_SUM(i), &summary, sizeof summary);
        if (entry) {
            if (cost > CT_LIMIT - turn) return 0;
            turn += cost;
        }
    }
    ctl_offset[p[4]] = pos;
    if (n - pos != 17u * p[5]) return 0;
    while (pos < n) {
        unsigned end = pos + 17;
        while (pos < end && p[pos]) {
            if (p[pos] < 32 || p[pos] > 126) return 0;
            ++pos;
        }
        if (pos == end) return 0;
        while (pos < end) if (p[pos++]) return 0;
    }
    ctl_image = p;
    return 1;
}
#undef CT_SUM
#undef CT_ARM

static int ctl_invoke(unsigned op, ArtNative native, ArtCell *s, unsigned *sp, const unsigned *fault)
{
    if (op >= CT_WORDS || *sp > 8) return 0;
    unsigned args = ctl_size(ctl_types[op][0]), result = ctl_types[op][1];
    if (args > *sp) return 0;
    unsigned base = *sp - args, next = base + ctl_size(result);
    if (next > 8) return 0;
    native(op, s + base);
    if (*fault || (result == CT_FLAG && s[base].u > 1)) return 0;
    *sp = next;
    return 1;
}

static int ctl_run(unsigned finish, ArtNative native, unsigned *fuel, const unsigned *fault)
{
    const uint8_t *p = ctl_image;
    ArtCell s[8];
    struct { uint16_t pc, end; } ret[7];
    unsigned sp = 0, rp = 0;
    if (!p || finish > 1 || !native || !fuel || !fault || *fault) return 0;
    unsigned pc = ctl_offset[p[6 + finish]] + 5, end = pc + p[pc - 1];
    for (;;) {
        if (!*fuel) return 0;
        --*fuel;
        if (pc == end) {
            if (!rp) return !sp;
            pc = ret[--rp].pc;
            end = ret[rp].end;
            continue;
        }
        unsigned op = p[pc++];
        if (op < 64) {
            if (!ctl_invoke(op, native, s, &sp, fault) || ctl_image != p) return 0;
        } else if (op >= 192) {
            s[sp++].u = op - 192;
        } else if (op >= 128) {
            ret[rp].pc = pc;
            ret[rp++].end = end;
            pc = ctl_offset[op - 128] + 5;
            end = pc + p[pc - 1];
        } else if (op >= 96) {
            s[sp++].u = op - 96;
        } else switch (op) {
        case CT_IF: case CT_ELSE: {
            unsigned skip = p[pc++];
            if (op == CT_ELSE || !s[--sp].u) pc += skip;
            break;
        }
        case CT_THEN: break;
        case CT_LITERAL:
            s[sp++].u = (uint32_t)p[pc] | (uint32_t)p[pc+1] << 8 |
                        (uint32_t)p[pc+2] << 16 | (uint32_t)p[pc+3] << 24;
            pc += 4;
            break;
        case CT_TRUE: case CT_FALSE: s[sp++].u = op == CT_TRUE; break;
        case CT_DROP: --sp; break;
        case CT_DUP: case CT_OVER:
            s[sp].u = s[sp - (op == CT_DUP ? 1 : 2)].u;
            ++sp;
            break;
        case CT_ZERO: s[sp-1].u = !s[sp-1].u; break;
        default: {
            uint32_t y = s[--sp].u, x = s[sp-1].u;
            switch (op) {
            case CT_SWAP: s[sp-1].u = y; s[sp++].u = x; continue;
            case CT_ADD: x += y; break;
            case CT_SUB: case CT_ELAPSED: x -= y; break;
            case CT_LT: x = (int32_t)x < (int32_t)y; break;
            case CT_GT: x = (int32_t)x > (int32_t)y; break;
            case CT_UGT: x = x > y; break;
            case CT_EQ: x = x == y; break;
            case CT_NE: x = x != y; break;
            case CT_AND: x &= y; break;
            case CT_OR: x |= y; break;
            case CT_XOR: x ^= y; break;
            default: return 0;
            }
            s[sp-1].u = x;
        }
        }
    }
}
