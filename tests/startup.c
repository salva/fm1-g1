#include <assert.h>
#include <stdio.h>
#include "../app/startup.h"

static char source[1641], edited[1641];
static G1Launch launch;

static int replace(const char *old, const char *replacement)
{
    const char *at = strstr(source, old);
    assert(at);
    int n = snprintf(edited, sizeof edited, "%.*s%s%s", (int)(at-source),
                     source, replacement, at + strlen(old));
    assert(n > 0 && (unsigned)n < sizeof edited);
    return startup_run(&launch, (const uint8_t *)edited, n);
}

int main(void)
{
    FILE *f = fopen("core/forth/startup.fs", "rb");
    assert(f);
    unsigned n = fread(source, 1, sizeof source, f);
    assert(n && n < 1640 && feof(f));
    fclose(f);
    assert(startup_run(&launch, (const uint8_t *)source, n));
    assert(launch.services == 3 && launch.program[0] == fs_name_pack("transprt.bc", 0));
    assert(launch.program[18] == fs_name_pack("plunk.bc", 0));
    assert(launch.preset[4] == fs_name_pack("moon.pr", 0));
    assert(launch.mixed == fs_name_pack("mixed.sm", 0));
    assert(launch.drums == fs_name_pack("drums.sm", 0));
    assert(replace("midi-out stems", "stems midi-out"));
    assert(!memcmp(launch.actions, (uint8_t[]){START_ENGINE, START_STEMS, START_MIDI,
                                               START_PROJECT, START_UI, 0}, 6));
    assert(replace("midi-out stems", "") && launch.services == 0);
    assert(replace("midi-out stems", "midi-out") && launch.services == 1);
    assert(replace("midi-out stems", "stems") && launch.services == 2);
    assert(replace("\"cozy.pr\"  preset   \"orbit.pr\"  preset",
                   "\"orbit.pr\" preset \"cozy.pr\" preset"));
    assert(launch.preset[0] == fs_name_pack("orbit.pr", 0));
    assert(!replace("orbit.pr", "cozy.pr"));
    assert(!replace("buttons.bc", "policy.bc"));
    assert(!replace("mixed.sm", "drums.sm"));
    assert(!replace("transprt.bc", "transport.bc"));
    assert(!replace("\"mixed.sm\"", ""));
    assert(!replace("mixed\n", "\n"));
    assert(!replace("drums ;", "drums \"other.sm\" drums ;"));
    assert(!replace("panel animations", "animations"));
    assert(!replace("project ui", "ui project"));
    assert(!replace("project ui", "project"));
    assert(!replace("project ui", "project stems ui"));
    assert(!replace("midi-out stems", "midi-out midi-out"));
    assert(!replace("engine\n", "stems engine\n"));
    assert(!replace(": panel", ": x x ; : panel"));
    assert(!replace(": panel", ": x y ; : y ; : panel"));
    assert(!replace(": panel", ": engine ; : panel"));
    assert(!replace(": panel", ": panel ; : panel"));
    assert(!replace(": panel", ": x : panel"));
    assert(!replace(": panel", ": a ; : b a a a a a a a a ; : c b b b b b b b b ; "
                              ": d c c c c c c c c ; d : panel"));
    assert(!replace("project ui", "project ui ;"));
    assert(!replace("project ui", "project ui unknown"));
    assert(!startup_run(&launch, (const uint8_t *)source, 0));
    memset(source+n, ' ', 1640-n);
    assert(startup_run(&launch, (const uint8_t *)source, 1639));
    assert(!startup_run(&launch, (const uint8_t *)source, 1640));
    source[n] = 0;
    assert(!startup_run(&launch, (const uint8_t *)source, n+1));
}
