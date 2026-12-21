#pragma once
#include <stdint.h>

enum G1Task { G1_CONTROL, G1_LCD, G1_STORAGE, G1_COMMS, G1_RENDER, G1_IDLE, G1_TASKS };

/* CPU0 foreground only. Boot returns in Control, before any worker runs.
 * Linux reboot from Control discards worker stacks, waits and all wakes.
 * The application must reset shared state and release resources itself. */
void app_boot(void);
/* g1_clock consumes up to 32 elapsed milliseconds, retaining the rest,
 * without switching tasks. g1_pass pumps exactly once, then taskYIELDs;
 * Control's app_loop needs only g1_pass. Inside nested critical sections
 * requests coalesce into one pump, then any yield, at the outermost exit. */
void g1_clock(void);
void g1_pass(void);
void g1_wake(enum G1Task task);       /* one pending bit, never yields */
/* Outside critical sections, from boot return or first worker instruction:
 * 1 consumes all pending wakes, 0 means timeout. Zero polls, UINT32_MAX
 * waits indefinitely. Finite waits plus unpumped platform milliseconds
 * must fit below UINT32_MAX. */
unsigned g1_wait(uint32_t ms);
uint32_t g1_stack_left(enum G1Task task); /* untouched bytes; Control unknown (0) */

/* Workers must never return. Linux Idle advances kernel ticks only; the
 * platform clock and I/O advance when Control returns to the simulator. */
void g1_lcd_task(void *arg);
void g1_storage_task(void *arg);
void g1_comms_task(void *arg);
void g1_render_task(void *arg);
void g1_stack_floor(uintptr_t low);
