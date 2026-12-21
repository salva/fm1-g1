#pragma once
#include <stdint.h>

void app_boot(void);
void app_loop(void);
void g1_send_frame(void);
void g1_band_sent(void);
uint32_t g1_lcd_stack_left(void);
/* Platform side: these run in different tasks, never simultaneously. */
void g1_lcd_frame(void);
void g1_midi_slice(void);
void g1_stack_floor(uintptr_t low);
