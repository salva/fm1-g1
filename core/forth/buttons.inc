/* Generated from buttons.fs by tools/compile_art.py. 197 bytes in XIP flash. */
#include "../artforth.h"
void art_builtin(unsigned, ArtCell *);
uint32_t h1_button_leds(void)
{
    static void *const globals[] = {
        (void *)&seq,
        (void *)&page,
        (void *)&tsec,
        (void *)&page_button,
        (void *)&st.ip,
        (void *)&st.inst,
        (void *)&vis.beat,
        (void *)&st.hud,
        (void *)&st.keys[3],
        (void *)&st.octave,
    };
#ifdef G1_SYSTEM
    const uint8_t *code = g1_forth_file(SYS_BUTTONS);
    if (!code) return 0;
#else
    static const uint8_t code[] = {
        161,120,2,49,0,144,70,(((offsetof(SeqInfo,mode))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,mode))<65536?1:-1])),((offsetof(SeqInfo,mode))>>8),5,(((SEQ_LOOP)&255)+0*sizeof(char[(uint32_t)(SEQ_LOOP)<256?1:-1])),54,255,5,2,139,
        0,254,22,144,70,(((offsetof(SeqInfo,playing))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,playing))<65536?1:-1])),((offsetof(SeqInfo,playing))>>8),255,5,5,(((H1_BTN_PLAY)&255)+0*sizeof(char[(uint32_t)(H1_BTN_PLAY)<256?1:-1])),2,42,0,144,70,
        (((offsetof(SeqInfo,write))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,write))<65536?1:-1])),((offsetof(SeqInfo,write))>>8),255,5,5,(((H1_BTN_REC)&255)+0*sizeof(char[(uint32_t)(H1_BTN_REC)<256?1:-1])),2,42,0,0,162,25,62,79,60,120,
        1,145,16,5,(((PG_HOME)&255)+0*sizeof(char[(uint32_t)(PG_HOME)<256?1:-1])),55,145,16,5,(((PG_BUTTONS)&255)+0*sizeof(char[(uint32_t)(PG_BUTTONS)<256?1:-1])),50,59,255,8,145,16,
        147,25,67,2,42,0,148,149,18,15,(((sizeof(InstParams))&255)+0*sizeof(char[(uint32_t)(sizeof(InstParams))<256?1:-1])),14,(((offsetof(InstParams,arp))&255)+0*sizeof(char[(uint32_t)(offsetof(InstParams,arp))<65536?1:-1])),((offsetof(InstParams,arp))>>8),18,255,
        17,145,16,5,(((PG_ARP)&255)+0*sizeof(char[(uint32_t)(PG_ARP)<256?1:-1])),54,150,16,229,32,60,255,5,5,(((H1_BTN_ARP)&255)+0*sizeof(char[(uint32_t)(H1_BTN_ARP)<256?1:-1])),2,
        42,0,151,18,255,5,5,(((H1_BTN_EDIT)&255)+0*sizeof(char[(uint32_t)(H1_BTN_EDIT)<256?1:-1])),2,42,0,152,18,255,5,5,
        (((H1_BTN_SEL)&255)+0*sizeof(char[(uint32_t)(H1_BTN_SEL)<256?1:-1])),2,42,0,153,20,161,50,255,5,5,(((H1_BTN_OCTDN)&255)+0*sizeof(char[(uint32_t)(H1_BTN_OCTDN)<256?1:-1])),2,42,0,153,
        20,161,51,255,5,5,(((H1_BTN_OCTUP)&255)+0*sizeof(char[(uint32_t)(H1_BTN_OCTUP)<256?1:-1])),2,42,0,1,144,70,(((offsetof(SeqInfo,loop_state))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_state))<65536?1:-1])),((offsetof(SeqInfo,loop_state))>>8),5,
        (((LOOP_REC)&255)+0*sizeof(char[(uint32_t)(LOOP_REC)<256?1:-1])),54,144,70,(((offsetof(SeqInfo,loop_state))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_state))<65536?1:-1])),((offsetof(SeqInfo,loop_state))>>8),5,(((LOOP_DUB)&255)+0*sizeof(char[(uint32_t)(LOOP_DUB)<256?1:-1])),54,60,121,80,144,70,(((offsetof(SeqInfo,loop_state))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_state))<65536?1:-1])),((offsetof(SeqInfo,loop_state))>>8),
        5,(((LOOP_PLAY)&255)+0*sizeof(char[(uint32_t)(LOOP_PLAY)<256?1:-1])),54,60,255,5,5,(((H1_BTN_PLAY)&255)+0*sizeof(char[(uint32_t)(H1_BTN_PLAY)<256?1:-1])),2,42,0,144,70,(((offsetof(SeqInfo,loop_state))&255)+0*sizeof(char[(uint32_t)(offsetof(SeqInfo,loop_state))<65536?1:-1])),((offsetof(SeqInfo,loop_state))>>8),5,
        (((LOOP_ARMED)&255)+0*sizeof(char[(uint32_t)(LOOP_ARMED)<256?1:-1])),54,146,16,225,29,177,1,195,32,59,80,60,255,5,5,
        (((H1_BTN_REC)&255)+0*sizeof(char[(uint32_t)(H1_BTN_REC)<256?1:-1])),2,42,0,1,
    };
#endif
    ArtCell local[2] = {{0}}, data[3];
    const uint8_t *ret[2];
    panel_run(code, globals, art_builtin, local, data, ret);
    return local[0].u;
}
