/* CPU0 only. No interrupt enters FreeRTOS.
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
#define WORKER_WORDS(bytes) 16384u
static StackType_t host_main[256] __attribute__((aligned(8))); /* swapcontext saves the live stack */
#else
#define WORKER_WORDS(bytes) ((bytes) / sizeof(StackType_t))
extern char _ustack_lo[], _ustack_top[];
extern void shim_ctx_switch(uint32_t *saved, uint32_t next);
#endif

#define STACK(words) struct { volatile uint32_t guard[2]; StackType_t data[words]; }
static struct {
    STACK(configMINIMAL_STACK_SIZE) idle;
    STACK(WORKER_WORDS(4096)) lcd;
    STACK(WORKER_WORDS(6144)) storage;
    STACK(WORKER_WORDS(4096)) comms;
    STACK(WORKER_WORDS(6144)) render;
} stacks PLAT_POOL __attribute__((aligned(8)));
#define AREA(s) { stacks.s.guard, stacks.s.data, sizeof stacks.s.data / sizeof(StackType_t) }
static const struct {
    volatile uint32_t *guard;
    StackType_t *data;
    unsigned words;
} area[G1_TASKS] = {
    [G1_IDLE] = AREA(idle), [G1_LCD] = AREA(lcd),
    [G1_STORAGE] = AREA(storage), [G1_COMMS] = AREA(comms),
    [G1_RENDER] = AREA(render)
};
static StaticTask_t tcbs[G1_TASKS];
static TaskHandle_t handles[G1_TASKS];
static unsigned depth, pending, clock_pending;
static uint32_t last_ms;
#ifndef PLAT_HOST
/* Wall time, including interrupt service. Attribute only actual task
 * changes; a yield that returns to the same task isn't a handoff. */
static volatile uint32_t longest_run[G1_TASKS];
static uint32_t switched_at;
#endif
#ifdef PLAT_HOST
static uint32_t advanced;
#endif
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
    for (unsigned i = G1_LCD; i < G1_TASKS; i++)
        configASSERT(area[i].guard[0] == MARK && area[i].guard[1] == MARK);
}

static void paint(unsigned i)
{
    area[i].guard[0] = area[i].guard[1] = MARK;
    for (unsigned n = 0; n < area[i].words; n++) area[i].data[n] = MARK;
}

uint32_t g1_stack_left(enum G1Task task)
{
    unsigned n = 0;
    configASSERT((unsigned)task < G1_TASKS);
    check_stacks();
    while (n < area[task].words && area[task].data[n] == MARK) n++;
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
    if (--depth) return;
    if (clock_pending) {
        clock_pending = 0;
        g1_clock();
    }
    if (pending) {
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
} context[G1_TASKS];

static unsigned current(void)
{
    TaskHandle_t task = xTaskGetCurrentTaskHandle();
    for (unsigned i = 0; i < G1_TASKS; i++)
        if ((void *)task == (void *)&tcbs[i]) return i;
    g1_rtos_fault();
}

#ifndef PLAT_HOST
static void check_sp(unsigned task, uintptr_t sp, unsigned room)
{
    uintptr_t low = task == G1_CONTROL ? (uintptr_t)_ustack_lo : (uintptr_t)area[task].data;
    uintptr_t high = task == G1_CONTROL ? (uintptr_t)_ustack_top :
                     (uintptr_t)(area[task].data + area[task].words);
    configASSERT(!(sp & 3u) && sp >= low + room && sp < high);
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
#ifdef PLAT_HOST
    configASSERT(swapcontext(&context[from].machine, &context[to].machine) == 0);
#else
    /* A live local bounds the outgoing stack approximately. The incoming SP
     * must address the complete 13-word frame, never a skipped canary. */
    check_sp(from, (uintptr_t)&from, 256);
    check_sp(to, context[to].sp + 12 * sizeof(StackType_t), 12 * sizeof(StackType_t));
    uint32_t end = plat_ticks24();
    uint32_t span = end - switched_at;
    if (switched_at && span > longest_run[from]) longest_run[from] = span;
    switched_at = end;
    shim_ctx_switch(&context[from].sp, context[to].sp);
#endif
    configASSERT(current() == from);
}

static void start_task(void)
{
    unsigned i = current();
    configASSERT(i != G1_CONTROL);
    context[i].entry(context[i].arg);
    g1_rtos_fault();
}

static void adopted(void *arg) { (void)arg; g1_rtos_fault(); }
void vPortEndScheduler(void) { g1_rtos_fault(); }
static unsigned creating;

#ifdef PLAT_HOST
static void init_machine(unsigned i)
{
    ucontext_t *ctx = &context[i].machine;
    configASSERT(getcontext(ctx) == 0);
    ctx->uc_stack.ss_sp = area[i].data;
    ctx->uc_stack.ss_size = area[i].words * sizeof(StackType_t);
    ctx->uc_stack.ss_flags = 0;
    ctx->uc_link = NULL;
    makecontext(ctx, start_task, 0);
}
#endif

StackType_t *pxPortInitialiseStack(StackType_t *top, TaskFunction_t entry, void *arg)
{
    if (entry == adopted) return top; /* never write a synthetic frame over boot */
    unsigned i = creating;
    configASSERT(i > G1_CONTROL && i < G1_TASKS && !context[i].entry);
    context[i].entry = entry;
    context[i].arg = arg;
#ifdef PLAT_HOST
    init_machine(i);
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
    *tcb = &tcbs[G1_IDLE];
    *stack = stacks.idle.data;
    *words = configMINIMAL_STACK_SIZE;
}

BaseType_t xPortStartScheduler(void)
{
    /* V10.6.2 returns through vTaskStartScheduler without clearing running.
     * Match its portDISABLE_INTERRUPTS, then resume the existing main loop. */
    configASSERT(depth == 1 && !pending && current() == G1_CONTROL);
    portENABLE_INTERRUPTS();
    return pdTRUE;
}

static void worker(unsigned i, TaskFunction_t entry, const char *name)
{
    creating = i;
    handles[i] = xTaskCreateStatic(entry, name, area[i].words, NULL, 1, area[i].data, &tcbs[i]);
    configASSERT(handles[i]);
}

void app_boot(void)
{
    last_ms = plat_ms();
#ifdef PLAT_HOST
    advanced = 0;
    if (handles[G1_CONTROL]) {
        configASSERT(current() == G1_CONTROL && !depth && !pending && !clock_pending &&
                     xTaskGetSchedulerState() == taskSCHEDULER_RUNNING);
        check_stacks();
        /* V10.6.2 suspend removes even indefinite notification waits and
         * recomputes the next deadline. Keep kernel time and the live Control
         * stack; no old worker continuation may run after this point. */
        for (unsigned i = G1_LCD; i < G1_IDLE; i++) vTaskSuspend(handles[i]);
        for (unsigned i = G1_CONTROL; i < G1_IDLE; i++) {
            (void)xTaskNotifyStateClear(handles[i]);
            (void)ulTaskNotifyValueClear(handles[i], UINT32_MAX);
        }
        for (unsigned i = G1_LCD; i < G1_TASKS; i++) {
            paint(i);
            init_machine(i);
            if (i != G1_IDLE) vTaskResume(handles[i]);
        }
        return;
    }
    StackType_t *main_stack = host_main;
    unsigned words = sizeof host_main / sizeof *host_main;
#else
    StackType_t *main_stack = (StackType_t *)(void *)_ustack_lo;
    unsigned words = ((uintptr_t)_ustack_top - (uintptr_t)_ustack_lo) / sizeof *main_stack;
#endif
    for (unsigned i = G1_LCD; i < G1_TASKS; i++) paint(i);
    g1_stack_floor((uintptr_t)stacks.idle.data);
    worker(G1_LCD, g1_lcd_task, "LCD");
    worker(G1_STORAGE, g1_storage_task, "Storage");
    worker(G1_COMMS, g1_comms_task, "Comms");
    worker(G1_RENDER, g1_render_task, "Render");
    /* V10.6.2 selects the last equal-priority task created before start. */
    handles[G1_CONTROL] = xTaskCreateStatic(adopted, "Control", words, NULL, 1,
                                            main_stack, &tcbs[G1_CONTROL]);
    configASSERT(handles[G1_CONTROL]);
    creating = G1_IDLE;
    vTaskStartScheduler();
    configASSERT(xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && current() == G1_CONTROL && !depth);
}

static uint32_t elapsed_ms(void)
{
    uint32_t elapsed = plat_ms() - last_ms;
#ifdef PLAT_HOST
    /* Do not count the simulator catching up with Idle twice. */
    uint32_t paid = elapsed < advanced ? elapsed : advanced;
    advanced -= paid;
    last_ms += paid;
    elapsed -= paid;
#endif
    return elapsed;
}

void g1_clock(void)
{
    if (depth) {
        clock_pending = 1;
        return;
    }
    uint32_t elapsed = elapsed_ms();
    if (elapsed > 32) elapsed = 32;
    last_ms += elapsed;
    while (elapsed--) (void)xTaskIncrementTick();
}

/* The cooperative kernel yields on each Idle iteration. Keep interrupts
 * enabled and leave watchdog feeding to the platform's Control loop. */
void vApplicationIdleHook(void)
{
#ifdef PLAT_HOST
    /* The simulator's millisecond driver is itself blocked in Control. */
    if (!elapsed_ms()) {
        ++advanced;
        (void)xTaskIncrementTick();
        return;
    }
#endif
    g1_clock();
}

void g1_pass(void)
{
    g1_clock();
    taskYIELD();
}

void g1_wake(enum G1Task task)
{
    configASSERT((unsigned)task < G1_IDLE && handles[task]);
    configASSERT(xTaskNotify(handles[task], 1, eSetBits) == pdPASS);
}

unsigned g1_wait(uint32_t ms)
{
    configASSERT(!depth && current() != G1_IDLE);
    if (ms && ms != portMAX_DELAY) {
        /* A relative timeout starts now, not at the last foreground poll.
         * Include unpumped ticks without flushing a long backlog in one pass. */
        uint32_t debt = elapsed_ms();
        /* Never spin through tick debt or turn a finite wait into forever.
         * Services use short deadlines; reject an unrepresentable wait. */
        configASSERT(debt < portMAX_DELAY - ms);
        ms += debt;
    }
    return ulTaskNotifyTake(pdTRUE, ms) != 0;
}
