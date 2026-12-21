/* CPU0 only. No interrupt enters FreeRTOS, and no task may block on time.
 * The existing fm1-base loop becomes the control task without unwinding it. */
#ifdef PLAT_HOST
#define _XOPEN_SOURCE 700
#include <ucontext.h>
#include <stdlib.h>
#endif
#include "plat.h"
#include "FreeRTOS.h"
#include "task.h"
#include "scheduler.h"

#if configUSE_PREEMPTION || configUSE_TIME_SLICING || configCHECK_FOR_STACK_OVERFLOW || \
    configUSE_TRACE_FACILITY || INCLUDE_uxTaskGetStackHighWaterMark || INCLUDE_uxTaskGetStackHighWaterMark2
#error The borrowed live main stack must never be painted by FreeRTOS
#endif

#ifdef PLAT_HOST
#define LCD_WORDS 16384
static StackType_t host_main[256] __attribute__((aligned(8))); /* swapcontext saves the live stack */
#else
#define LCD_WORDS 1024
extern char _ustack_lo[], _ustack_top[];
extern void shim_ctx_switch(uint32_t *saved, uint32_t next);
#endif

enum { CONTROL, LCD, IDLE, TASKS };
enum { READY, SEND, BAND, DONE };
static struct {
    volatile uint32_t guard_idle[2];
    StackType_t idle[configMINIMAL_STACK_SIZE];
    volatile uint32_t guard_lcd[2];
    StackType_t lcd[LCD_WORDS];
} stacks PLAT_POOL __attribute__((aligned(8)));
static StaticTask_t tcbs[TASKS];
static TaskHandle_t control, display;
static unsigned depth, pending, state;
static uint32_t last_ms, last_band;
#define MARK 0x4753544bu

__attribute__((noinline)) void g1_rtos_fault(void)
{
#ifdef PLAT_HOST
    abort();
#else
    for (;;) portMEMORY_BARRIER(); /* observable trap; watchdog/bootguard recover */
#endif
}

static void check_stacks(void)
{
    for (unsigned i = 0; i < 2; i++)
        configASSERT(stacks.guard_idle[i] == MARK && stacks.guard_lcd[i] == MARK);
}

uint32_t g1_lcd_stack_left(void)
{
    unsigned n = 0;
    check_stacks();
    while (n < LCD_WORDS && stacks.lcd[n] == MARK) n++;
    return n * sizeof(StackType_t);
}

/* Since IRQs and CPU1 never use kernel objects, critical sections only defer
 * cooperative switches. Do not mask audio or modify the caller's IRQ state. */
void g1_enter(void)
{
    depth++;
    portMEMORY_BARRIER();
}

void g1_exit(void)
{
    portMEMORY_BARRIER();
    configASSERT(depth);
    if (!--depth && pending) {
        pending = 0;
        g1_yield();
    }
}

/* One context per static TCB. Keep the saved SP outside private kernel
 * structures; the kernel's stack checking/debug facilities are disabled. */
static struct {
    TaskFunction_t entry;
    void *arg;
#ifdef PLAT_HOST
    ucontext_t machine;
#else
    uint32_t sp;
#endif
} context[TASKS];

static unsigned current(void)
{
    TaskHandle_t task = xTaskGetCurrentTaskHandle();
    for (unsigned i = 0; i < TASKS; i++)
        if ((void *)task == (void *)&tcbs[i]) return i;
    g1_rtos_fault();
}

#ifndef PLAT_HOST
static void check_sp(unsigned task, uintptr_t sp, unsigned room)
{
    uintptr_t low = task == CONTROL ? (uintptr_t)_ustack_lo : (uintptr_t)stacks.lcd;
    uintptr_t high = task == CONTROL ? (uintptr_t)_ustack_top : (uintptr_t)(stacks.lcd + LCD_WORDS);
    configASSERT(task != IDLE && !(sp & 3u) && sp >= low + room && sp < high);
}
#endif

void g1_yield(void)
{
    if (depth) {
        pending = 1; /* notification waits yield from inside a critical section */
        return;
    }
    check_stacks();
    unsigned from = current();
    vTaskSwitchContext();
    unsigned to = current();
    if (from == to) return;
    configASSERT(to != IDLE);
#ifdef PLAT_HOST
    configASSERT(swapcontext(&context[from].machine, &context[to].machine) == 0);
#else
    /* A live local bounds the outgoing stack approximately. The incoming SP
     * must address the complete 13-word frame, never a skipped canary. */
    check_sp(from, (uintptr_t)&from, 256);
    check_sp(to, context[to].sp + 12 * sizeof(StackType_t), 12 * sizeof(StackType_t));
    shim_ctx_switch(&context[from].sp, context[to].sp);
#endif
    configASSERT(current() == from);
}

static void start_task(void)
{
    unsigned i = current();
    configASSERT(i == LCD); /* idle means both ends of a handoff blocked */
    context[i].entry(context[i].arg);
    g1_rtos_fault();
}

static void adopted(void *arg) { (void)arg; g1_rtos_fault(); }
void vPortEndScheduler(void) { g1_rtos_fault(); }
static void lcd_task(void *arg);

StackType_t *pxPortInitialiseStack(StackType_t *top, TaskFunction_t entry, void *arg)
{
    if (entry == adopted) return top; /* never write a synthetic frame over boot */
    unsigned i = entry == lcd_task ? LCD : IDLE;
    context[i].entry = entry;
    context[i].arg = arg;
#ifdef PLAT_HOST
    ucontext_t *ctx = &context[i].machine;
    configASSERT(getcontext(ctx) == 0);
    ctx->uc_stack.ss_sp = i == LCD ? stacks.lcd : stacks.idle;
    ctx->uc_stack.ss_size = i == LCD ? sizeof stacks.lcd : sizeof stacks.idle;
    ctx->uc_link = NULL;
    makecontext(ctx, start_task, 0);
#else
    /* fm1-base ctx.S pops {pc,r15-r4}; top is already aligned by tasks.c. */
    for (unsigned j = 1; j <= 13; j++) top[-(int)j] = (uint32_t)(uintptr_t)start_task;
    top -= 13;
    context[i].sp = (uint32_t)(uintptr_t)top;
#endif
    return top;
}

void vApplicationGetIdleTaskMemory(StaticTask_t **tcb, StackType_t **stack, uint32_t *words)
{
    *tcb = &tcbs[IDLE];
    *stack = stacks.idle;
    *words = configMINIMAL_STACK_SIZE;
}

BaseType_t xPortStartScheduler(void)
{
    /* V10.6.2 returns through vTaskStartScheduler without clearing running.
     * Match its portDISABLE_INTERRUPTS, then resume the existing main loop. */
    configASSERT(depth == 1 && !pending && current() == CONTROL);
    portENABLE_INTERRUPTS();
    return pdTRUE;
}

void app_boot(void)
{
    last_ms = plat_ms();
#ifdef PLAT_HOST
    if (control) {
        /* Simulated power cycles reuse this process and its blocked LCD task. */
        configASSERT(state == READY && current() == CONTROL);
        return;
    }
    StackType_t *main_stack = host_main;
    unsigned words = sizeof host_main / sizeof *host_main;
#else
    StackType_t *main_stack = (StackType_t *)(void *)_ustack_lo;
    unsigned words = ((uintptr_t)_ustack_top - (uintptr_t)_ustack_lo) / sizeof *main_stack;
#endif
    for (unsigned i = 0; i < 2; i++)
        stacks.guard_idle[i] = stacks.guard_lcd[i] = MARK;
    for (unsigned i = 0; i < LCD_WORDS; i++) stacks.lcd[i] = MARK;
    g1_stack_floor((uintptr_t)stacks.idle);
    display = xTaskCreateStatic(lcd_task, "LCD", LCD_WORDS, NULL, 1, stacks.lcd, &tcbs[LCD]);
    control = xTaskCreateStatic(adopted, "Control", words, NULL, 2, main_stack, &tcbs[CONTROL]);
    configASSERT(display && control);
    vTaskStartScheduler();
    configASSERT(xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && current() == CONTROL && !depth);
}

void app_loop(void)
{
    uint32_t elapsed = plat_ms() - last_ms;
    /* Bound backlog per pass; unsigned subtraction also handles wrap. */
    if (elapsed > 32) elapsed = 32;
    last_ms += elapsed;
    while (elapsed--) (void)xTaskIncrementTick();
}

static void wait_peer(void)
{
    configASSERT(ulTaskNotifyTake(pdTRUE, portMAX_DELAY) == 1);
}

static void lcd_task(void *arg)
{
    (void)arg;
    for (;;) {
        wait_peer();
        configASSERT(state == SEND);
        last_band = plat_ms();
        g1_lcd_frame();
        state = DONE; /* includes final DMA sync or SPI recovery */
        xTaskNotifyGive(control);
    }
}

void g1_band_sent(void)
{
    uint32_t now = plat_ms();
    if (state != SEND || now == last_band) return;
    last_band = now;
    state = BAND;
    xTaskNotifyGive(control);
    wait_peer();
    configASSERT(state == SEND);
}

void g1_send_frame(void)
{
    configASSERT(state == READY && current() == CONTROL);
    do {
        state = SEND;
        xTaskNotifyGive(display);
        wait_peer();
        configASSERT(state == BAND || state == DONE);
        if (state == BAND) g1_midi_slice();
    } while (state == BAND);
    state = READY;
}
