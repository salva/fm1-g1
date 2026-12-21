/* Linux regression with the real tasks/list kernel and ucontext port. */
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include "plat.h"
#include "FreeRTOS.h"
#include "task.h"
#include "scheduler.h"

static uint32_t now;
static uintptr_t floor_addr;
static TaskHandle_t task[G1_IDLE];
static unsigned generation, starts[G1_IDLE], turns[G1_IDLE], done;
static volatile float seed;
static enum { STARTUP, FAIR, TIMED, POLLING, RESET, CLEAN } mode;

uint32_t plat_ms(void) { return now; }

void g1_stack_floor(uintptr_t low)
{
    assert(!floor_addr && low && !(low & (portBYTE_ALIGNMENT - 1)));
    floor_addr = low;
}

static void check_control(void)
{
    assert(xTaskGetSchedulerState() == taskSCHEDULER_RUNNING);
    assert(xTaskGetCurrentTaskHandle() == task[G1_CONTROL]);
    assert(uxTaskGetNumberOfTasks() == G1_TASKS);
}

static void boot(unsigned next)
{
    TickType_t before = xTaskGetTickCount();
    ++generation;
    mode = next;
    done = 0;
    app_boot();
    if (!task[G1_CONTROL]) task[G1_CONTROL] = xTaskGetCurrentTaskHandle();
    check_control();
    assert(floor_addr && xTaskGetTickCount() == before);
    assert(!g1_wait(0));
    for (unsigned i = G1_LCD; i < G1_IDLE; ++i) assert(starts[i] < generation);
}

static void worker(unsigned i)
{
    const unsigned boot_id = generation;
    TaskHandle_t self = xTaskGetCurrentTaskHandle();
    if (!task[i]) task[i] = self;
    assert(task[i] == self && starts[i] < generation);
    for (unsigned j = 0; j < G1_IDLE; j++) assert(j == i || task[j] != self);
    starts[i] = generation;
    if (mode == STARTUP && i == G1_LCD) {
        assert(g1_wait(UINT32_MAX) == 1 && !g1_wait(0));
        g1_wake(G1_CONTROL);
    } else {
        assert(!g1_wait(0));
        if (mode == FAIR) {
            seed = (float)i;
            float local = seed;
            for (unsigned n = 0; n < 1000; n++) {
                ++turns[i];
                local += 0.125f;
                seed = -local;
                g1_pass();
                assert(xTaskGetCurrentTaskHandle() == self);
                assert(local == i + (n + 1) * 0.125f);
            }
        } else if (mode == TIMED) {
            TickType_t before = xTaskGetTickCount();
            if (i == G1_LCD) {
                assert(!g1_wait(3));
                g1_wake(G1_STORAGE);
                g1_wake(G1_STORAGE);
            } else if (i == G1_STORAGE) {
                assert(g1_wait(20) == 1 && !g1_wait(0));
            } else {
                assert(!g1_wait(3));
            }
            assert(xTaskGetTickCount() - before == 3);
            if (++done == G1_IDLE - 1) g1_wake(G1_CONTROL);
        } else if (mode == POLLING && i == G1_COMMS) {
            assert(!g1_wait(2));
            ++done;
        } else if (mode == RESET && i == G1_STORAGE) {
            (void)g1_wait(2);
            assert(0 && "stale timed continuation");
        }
    }
    assert(boot_id == generation);
    (void)g1_wait(UINT32_MAX);
    assert(0 && "stale indefinite continuation");
}

void g1_lcd_task(void *arg) { (void)arg; worker(G1_LCD); }
void g1_storage_task(void *arg) { (void)arg; worker(G1_STORAGE); }
void g1_comms_task(void *arg) { (void)arg; worker(G1_COMMS); }
void g1_render_task(void *arg) { (void)arg; worker(G1_RENDER); }

static void pump(unsigned expected)
{
    TickType_t before = xTaskGetTickCount();
    g1_clock();
    assert(xTaskGetTickCount() - before == expected);
    check_control();
}

static void guards(void)
{
    assert(!g1_stack_left(G1_CONTROL));
    for (unsigned i = G1_LCD; i < G1_TASKS; i++) {
        uint32_t left = g1_stack_left(i);
        assert(left > 0 && left < 65536);
        printf("task %u: %u host stack bytes untouched\n", i, (unsigned)left);
    }
    /* Damage the canary below Idle in an isolated child. */
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        struct rlimit zero = { 0, 0 };
        if (setrlimit(RLIMIT_CORE, &zero)) _exit(2);
        *(volatile uint32_t *)(floor_addr - sizeof(uint32_t)) = 0;
        g1_pass();
        _exit(1);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
}

int main(void)
{
    alarm(15);
    assert(xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED);
    now = UINT32_MAX - 2;
    boot(STARTUP);
    g1_wake(G1_LCD);
    g1_wake(G1_LCD);
    assert(g1_wait(UINT32_MAX) == 1);
    now = 3;
    pump(6);
    now += 77;
    pump(32);
    pump(32);
    pump(13);
    pump(0);

    boot(FAIR);
    for (unsigned n = 1; n <= 1000; ++n) {
        g1_pass();
        check_control();
        for (unsigned i = G1_LCD; i < G1_IDLE; ++i) assert(turns[i] == n);
    }
    g1_pass();

    boot(TIMED);
    TickType_t before = xTaskGetTickCount();
    assert(g1_wait(10) == 1 && done == G1_IDLE - 1);
    assert(xTaskGetTickCount() - before == 3);
    now += 3;
    pump(0); /* host catches up with Idle */
    now += 72;
    before = xTaskGetTickCount();
    assert(!g1_wait(5)); /* debt must not shorten a new timeout */
    assert(xTaskGetTickCount() - before == 77);
    guards();

    boot(POLLING);
    before = xTaskGetTickCount();
    now += 80;
    taskENTER_CRITICAL();
    taskENTER_CRITICAL();
    g1_pass();
    g1_pass();
    g1_clock();
    taskEXIT_CRITICAL();
    assert(xTaskGetTickCount() == before && starts[G1_COMMS] != generation);
    taskEXIT_CRITICAL();
    assert(xTaskGetTickCount() - before == 32 && starts[G1_COMMS] == generation);
    g1_pass();
    assert(xTaskGetTickCount() - before == 64 && !done);
    g1_pass();
    assert(xTaskGetTickCount() - before == 80 && !done);
    ++now;
    g1_pass();
    assert(!done);
    ++now;
    g1_pass();
    assert(done == 1);

    for (unsigned n = 0; n < 16; ++n) {
        now = n & 1 ? 0 : UINT32_MAX;
        boot(RESET);
        g1_pass();
        for (unsigned i = G1_LCD; i < G1_IDLE; ++i) assert(starts[i] == generation);
        g1_wake(G1_CONTROL);
        g1_wake(G1_LCD); /* ready with pending bit, timed Storage, blocked Comms */
        now += 1000;
        boot(CLEAN);
        pump(0);
        before = xTaskGetTickCount();
        assert(!g1_wait(4));
        assert(xTaskGetTickCount() - before == 4);
        for (unsigned i = G1_LCD; i < G1_IDLE; ++i) assert(starts[i] == generation);
    }
    alarm(0);
    puts("rtos: ok");
    return 0;
}
