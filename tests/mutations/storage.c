/* Reuse the NOR and worker fixtures with a single in-flight SONG edit. */
#define main g1fs_suite
#include "../g1fs.c"
#undef main

int main(void)
{
    memset(flash, 255, sizeof flash);
    work_boot(0);
    dirty = asked = 1;
    now += 16;
    work_service();
    assert(storage.op == WORK_SAVE);
    edits = 1;
    run_job();
    assert(storage.status == FS_OK);
    assert(!fs_read(FS_WORK, collect, 0, -1));
    printf("song saved:%u live:%u acks:%u dirty:%u asked:%u\n",
           result[storage.song_at + 7], song[7], acks, dirty, asked);
    return 0;
}
