/* Run the real decoder and VM with two selections sharing one file.
 * The tiny program copies the previous level into v1 before updating v0. */
#include <assert.h>
#include "../core/sound_library.c"

const InstDef *const insts[NINST];
void g_line(float a,float b,float c,float d,float e,float f) { assert(0); }
void g_disc(float a,float b,float c,float d) { assert(0); }
void g_ring(float a,float b,float c,float d,float e) { assert(0); }
void g_rect(float a,float b,float c,float d,float e) { assert(0); }
void g_glow(float a,float b,float c,float d) { assert(0); }
void art_builtin(unsigned id, ArtCell *s) { (void)id; (void)s; assert(0); }
void sound_code_window(unsigned size) { (void)size; assert(0); }
void g1_art_reset(void) {}
const uint8_t *g1_forth_prepare(unsigned key) { (void)key; assert(0); return NULL; }

int main(void)
{
    static _Alignas(SoundLibrary) uint8_t file[] = {
        0,0,0,0, 9,0,11,0, 0, 9,0,10,1,175,65,10,0, 0,0
    };
    sound_library = (const SoundLibrary *)file;
    SoundEntry a = {.display = 255, .program = 4}, b = a;
    Vis v = {.level = 0.5f};
    sound_begin(&a, 0);
    file[8] = 1; /* invalid match at start: drawing must not read it */
    sound_draw(&a, &v);
    assert(display.cells[0].f == 0.5f && display.cells[1].f == 0);
    v.level = 1;
    sound_draw(&a, &v);
    assert(display.cells[0].f == 1 && display.cells[1].f == 0.5f);
    sound_begin(&b, 0);
    assert(!ready && !loaded);
    file[8] = 0;
    sound_draw(&b, &v);
    assert(!ready); /* no draw-time retry */
    sound_begin(&b, 0);
    sound_draw(&b, &v);
    assert(ready && display.cells[1].f == 0);
    sound_end();
    assert(!ready && !loaded && !frame);
}
