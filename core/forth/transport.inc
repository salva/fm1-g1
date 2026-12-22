/* Generated from transport.fs by tools/compile_art.py. 521 bytes in XIP flash. */
#include "../artforth.h"
void art_builtin(unsigned, ArtCell *);
static SMALL void transport_native(unsigned id, ArtCell *s)
{
    switch (id) {
    case 0: loop_light(s[0].i); break;
    case 1: s[0].i = seq_accent(s[0].i); break;
    case 2: s[0].i = seq_grid_ticks(); break;
    default: art_builtin(id - 3, s); break;
    }
}
static void draw_seq_mark(void)
{
    static void *const globals[] = {
        (void *)&seq,
        (void *)&page,
        (void *)&tsec,
        (void *)&st.seq[6],
        (void *)&layers_n,
        (void *)&layer_rec_was,
        (void *)&st.steps,
    };
#ifdef G1_SYSTEM
    const uint8_t *code = g1_forth_file(SYS_TRANSPORT);
    if (!code) return;
#else
    static const uint8_t code[] = {
        144,70,(((offsetof(SeqInfo,mode))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,mode))<65536?1:-1])),((offsetof(SeqInfo,mode))>>8),5,(((SEQ_LOOP)&255)+0*sizeof(char[(uint32_t)(SEQ_LOOP)<256?1:-1])),54,255,5,2,114,0,254,35,2,205,
        0,161,55,144,70,(((offsetof(SeqInfo,nsteps))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,nsteps))<65536?1:-1])),((offsetof(SeqInfo,nsteps))>>8),161,51,59,255,21,2,248,0,161,
        123,82,144,70,(((offsetof(SeqInfo,nsteps))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,nsteps))<65536?1:-1])),((offsetof(SeqInfo,nsteps))>>8),50,255,8,2,176,1,82,71,123,254,
        240,0,146,16,198,29,177,4,195,32,1,161,120,79,148,16,
        50,79,5,(((NLAYER)&255)+0*sizeof(char[(uint32_t)(NLAYER)<256?1:-1])),50,59,255,41,207,79,38,208,68,7,102,67,
        220,149,16,161,55,79,148,16,162,43,54,59,255,11,2,50,
        0,255,3,194,254,1,204,254,1,230,182,10,79,71,120,254,
        204,1,144,70,(((offsetof(SeqInfo,loop_state))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_state))<65536?1:-1])),((offsetof(SeqInfo,loop_state))>>8),5,(((LOOP_ARMED)&255)+0*sizeof(char[(uint32_t)(LOOP_ARMED)<256?1:-1])),54,255,11,2,50,0,255,4,
        5,(((H1_PAL_WHITE)&255)+0*sizeof(char[(uint32_t)(H1_PAL_WHITE)<256?1:-1])),176,0,254,70,144,70,(((offsetof(SeqInfo,loop_state))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_state))<65536?1:-1])),((offsetof(SeqInfo,loop_state))>>8),5,(((LOOP_EMPTY)&255)+0*sizeof(char[(uint32_t)(LOOP_EMPTY)<256?1:-1])),55,144,70,(((offsetof(SeqInfo,loop_state))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_state))<65536?1:-1])),
        ((offsetof(SeqInfo,loop_state))>>8),5,(((LOOP_IDLE)&255)+0*sizeof(char[(uint32_t)(LOOP_IDLE)<256?1:-1])),55,59,255,53,144,70,(((offsetof(SeqInfo,loop_state))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_state))<65536?1:-1])),((offsetof(SeqInfo,loop_state))>>8),5,(((LOOP_PLAY)&255)+0*sizeof(char[(uint32_t)(LOOP_PLAY)<256?1:-1])),54,121,161,
        8,0,128,110,67,249,144,70,(((offsetof(SeqInfo,loop_pos))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_pos))<65536?1:-1])),((offsetof(SeqInfo,loop_pos))>>8),29,8,0,128,110,67,
        198,80,255,3,199,254,1,194,186,12,80,255,4,5,(((H1_PAL_GREEN)&255)+0*sizeof(char[(uint32_t)(H1_PAL_GREEN)<256?1:-1])),254,
        2,5,(((H1_PAL_RED)&255)+0*sizeof(char[(uint32_t)(H1_PAL_RED)<256?1:-1])),176,0,147,18,255,3,2,59,0,1,144,70,(((offsetof(SeqInfo,playing))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,playing))<65536?1:-1])),
        ((offsetof(SeqInfo,playing))>>8),144,70,(((offsetof(SeqInfo,write))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,write))<65536?1:-1])),((offsetof(SeqInfo,write))>>8),60,145,16,5,(((PG_SEQ)&255)+0*sizeof(char[(uint32_t)(PG_SEQ)<256?1:-1])),54,60,122,161,123,82,
        144,70,(((offsetof(SeqInfo,nsteps))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,nsteps))<65536?1:-1])),((offsetof(SeqInfo,nsteps))>>8),50,81,58,59,255,12,82,150,25,15,(((sizeof(st.steps[0]))&255)+0*sizeof(char[(uint32_t)(sizeof(st.steps[0]))<256?1:-1])),18,
        122,82,71,123,254,233,81,1,144,70,(((offsetof(SeqInfo,bars))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,bars))<65536?1:-1])),((offsetof(SeqInfo,bars))>>8),162,51,255,3,
        205,254,1,161,124,7,104,67,83,144,70,(((offsetof(SeqInfo,bars))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,bars))<65536?1:-1])),((offsetof(SeqInfo,bars))>>8),162,43,38,
        69,144,70,(((offsetof(SeqInfo,nsteps))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,nsteps))<65536?1:-1])),((offsetof(SeqInfo,nsteps))>>8),38,30,125,84,194,28,177,16,38,194,203,
        181,8,126,1,82,150,25,15,(((sizeof(st.steps[0]))&255)+0*sizeof(char[(uint32_t)(sizeof(st.steps[0]))<256?1:-1])),18,255,6,208,127,213,128,
        254,36,82,144,70,(((offsetof(SeqInfo,per_bar))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,per_bar))<65536?1:-1])),((offsetof(SeqInfo,per_bar))>>8),46,175,2,44,177,1,129,88,163,
        54,255,3,202,254,7,88,255,3,203,254,1,198,127,88,255,
        3,195,254,1,204,128,144,70,(((offsetof(SeqInfo,playing))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,playing))<65536?1:-1])),((offsetof(SeqInfo,playing))>>8),161,55,82,144,70,(((offsetof(SeqInfo,at))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,at))<65536?1:-1])),
        ((offsetof(SeqInfo,at))>>8),54,59,255,15,82,150,25,15,(((sizeof(st.steps[0]))&255)+0*sizeof(char[(uint32_t)(sizeof(st.steps[0]))<256?1:-1])),18,255,3,227,254,1,
        205,127,194,128,1,237,221,146,16,220,29,177,4,199,32,255,
        3,194,254,1,161,68,87,25,179,7,128,86,202,179,7,127,
        89,85,195,68,195,28,131,5,(((G_PAINT)&255)+0*sizeof(char[(uint32_t)(G_PAINT)<256?1:-1])),176,13,90,7,96,67,203,
        161,182,10,5,(((G_MAX)&255)+0*sizeof(char[(uint32_t)(G_MAX)<256?1:-1])),176,13,90,7,96,67,201,194,182,10,1,
        202,82,38,84,68,83,82,144,70,(((offsetof(SeqInfo,per_bar))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,per_bar))<65536?1:-1])),((offsetof(SeqInfo,per_bar))>>8),45,38,68,84,85,
        28,195,68,195,27,177,16,38,130,2,36,1,144,70,(((offsetof(SeqInfo,write))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,write))<65536?1:-1])),((offsetof(SeqInfo,write))>>8),
        161,55,144,70,(((offsetof(SeqInfo,playing))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,playing))<65536?1:-1])),((offsetof(SeqInfo,playing))>>8),58,59,82,144,70,(((offsetof(SeqInfo,cursor))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,cursor))<65536?1:-1])),((offsetof(SeqInfo,cursor))>>8),54,59,255,
        3,2,117,1,5,(((G_PAINT)&255)+0*sizeof(char[(uint32_t)(G_PAINT)<256?1:-1])),176,13,89,194,28,7,110,67,86,28,
        85,198,27,86,198,27,161,184,18,5,(((G_MAX)&255)+0*sizeof(char[(uint32_t)(G_MAX)<256?1:-1])),176,13,89,7,111,
        67,86,28,85,86,87,184,18,1,
    };
#endif
    ART_INVOKE(transport, code, NULL, globals, transport_native);
}
