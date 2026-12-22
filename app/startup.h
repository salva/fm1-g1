#pragma once
#include "fs_name.h"
#ifndef G1_FREERTOS
#include <string.h>
#endif

enum { START_ENGINE = 1, START_PROJECT, START_UI, START_MIDI, START_STEMS };
typedef struct {
    FsName program[19], preset[17], mixed, drums;
    unsigned services;
    uint8_t actions[6]; /* at most five distinct service starts, then zero */
#if G1_CTL_VM
    FsName control;
#endif
} G1Launch;

/* Interpret directly from immutable source. A definition becomes visible
 * only at ; so calls always descend to older definitions. The token budget
 * also bounds repeated expansion. Discard out on any error. */
static int startup_run(G1Launch *out, const uint8_t *src, unsigned n)
{
    enum { Colon, End, Program, Preset, Mixed, Drums,
#if G1_CTL_VM
           Control,
#endif
           Engine, Project, Ui,
           Midi, Stems, User };
    static const char native[][9] = {
        ":", ";", "program", "preset", "mixed", "drums",
#if G1_CTL_VM
        "control",
#endif
        "engine",
        "project", "ui", "midi-out", "stems"
    };
    struct { uint16_t at, len; } dict[8];
    uint16_t ret[8];
    unsigned pc = 0, depth = 0, defs = 0, defining = 0, budget = 512;
    unsigned programs = 0, presets = 0, next = Engine, actions = 0;
    FsName top = 0;
    if (!src || !out || !n || n >= 1640) return 0;
    memset(out, 0, sizeof *out);
    while (pc < n) {
        unsigned start = pc, c = src[pc++];
        if (c == ' ' || (c >= 9 && c <= 13)) continue;
        if (c == '\\') {
            while (pc < n && src[pc] != '\n' && src[pc] != '\r') {
                if (!src[pc++]) return 0;
            }
            continue;
        }
        if (!budget-- || c < 33) return 0;
        while (pc < n && src[pc] > ' ') ++pc;
        unsigned len = pc - start;
        const uint8_t *word = src + start;
        if (c == '"') {
            char text[12];
            if (defining == 1 || len < 3 || len > 13 || word[len-1] != '"') return 0;
            memcpy(text, word+1, len-2);
            text[len-2] = 0;
            FsName name = fs_name_pack(text, 0);
            if (!name || top || next != Engine) return 0;
            if (!defining) top = name;
            continue;
        }
        unsigned op = 0;
        for (; op < User; ++op)
            if (len <= 8 && !native[op][len] &&
                !memcmp(word, native[op], len)) break;
        unsigned i = 0;
        if (op == User) {
            while (i < defs && (dict[i].len != len ||
                   memcmp(word, src + dict[i].at, len))) ++i;
            if (defining == 1) {
                if (i != defs) return 0;
                dict[i].at = start;
                dict[i].len = len;
                defining = 2;
                continue;
            }
            if (i == defs) return 0;
        }
        if (defining == 1) return 0;
        if (op == Colon) {
            if (defining || depth || top || defs == 8 || next != Engine) return 0;
            defining = 1;
        } else if (op == End) {
            if (defining) {
                ++defs;
                defining = 0;
            } else if (depth) pc = ret[--depth];
            else return 0;
        } else if (defining) continue;
        else if (op == User) {
            ret[depth++] = pc;
            pc = dict[i].at + dict[i].len;
        } else if (op < Engine) {
            if (!top || top == out->mixed || top == out->drums) return 0;
#if G1_CTL_VM
            if (top == out->control) return 0;
#endif
            for (unsigned j = 0; j < programs; ++j)
                if (out->program[j] == top) return 0;
            for (unsigned j = 0; j < presets; ++j)
                if (out->preset[j] == top) return 0;
            if (op == Program && programs < 19) out->program[programs++] = top;
            else if (op == Preset && presets < 17) out->preset[presets++] = top;
            else if (op == Mixed && !out->mixed) out->mixed = top;
            else if (op == Drums && !out->drums) out->drums = top;
#if G1_CTL_VM
            else if (op == Control && !out->control) out->control = top;
#endif
            else return 0;
            top = 0;
        } else {
            if (op >= Midi) {
                unsigned bit = 1u << (op - Midi);
                if (next != Project || (out->services & bit)) return 0;
                out->services |= bit;
            } else {
                if (top || op != next || programs != 19 || presets != 17 ||
                    !out->mixed || !out->drums) return 0;
#if G1_CTL_VM
                if (!out->control) return 0;
#endif
                ++next;
            }
            out->actions[actions++] = START_ENGINE + op - Engine;
        }
    }
    return !defining && !depth && next == Ui + 1;
}
