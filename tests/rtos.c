/* Host regression: link the real FreeRTOS tasks/list and G1 ucontext port. */
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include "plat.h"
#include "FreeRTOS.h"
#include "task.h"
#include "scheduler.h"

static uint32_t now;
static TaskHandle_t control, lcd;
static unsigned floors, bands, stride, sent, slices;
static enum { QUIET, REQUESTED, DRAWING, SLICE, COMPLETE } phase;
static volatile float seed;

uint32_t plat_ms(void) { return now; }

void g1_stack_floor(uintptr_t low)
{
    assert(low && !(low & (portBYTE_ALIGNMENT - 1)));
    assert(++floors == 1);
}

static void check_control(void)
{
    assert(xTaskGetSchedulerState() == taskSCHEDULER_RUNNING);
    assert(xTaskGetCurrentTaskHandle() == control);
    assert(uxTaskGetNumberOfTasks() == 3);
}

void g1_midi_slice(void)
{
    check_control();
    assert(phase == SLICE && stride && sent == (slices + 1) * stride);
    ++slices;
    seed = -(float)slices;
    /* A band report outside the LCD send phase must not notify anyone. */
    g1_band_sent();
    phase = DRAWING;
}

void g1_lcd_frame(void)
{
    if (!lcd) lcd = xTaskGetCurrentTaskHandle();
    assert(lcd && lcd != control && xTaskGetCurrentTaskHandle() == lcd);
    assert(phase == REQUESTED);
    phase = DRAWING;
    seed = 0.25f;
    float local = seed;
    for (unsigned i = 1; i <= bands; ++i) {
        sent = i;
        if (stride && i % stride == 0) {
            ++now;
            phase = SLICE;
        }
        local += 0.5f;
        g1_band_sent();
        assert(xTaskGetCurrentTaskHandle() == lcd && phase == DRAWING);
        assert(local == 0.25f + 0.5f * i);
        assert(slices == (stride ? i / stride : 0));
    }
    phase = COMPLETE; /* control may return only after the final sync */
}

static void frame(unsigned count, unsigned every)
{
    check_control();
    assert(phase == QUIET);
    bands = count;
    stride = every; /* zero freezes the clock for the entire frame */
    sent = slices = 0;
    seed = 3.125f;
    float local = seed + count;
    phase = REQUESTED;
    g1_send_frame();
    check_control();
    assert(local == 3.125f + count);
    assert(phase == COMPLETE && sent == count);
    assert(slices == (every ? count / every : 0));
    phase = QUIET;
    g1_band_sent();
    assert(ulTaskNotifyTake(pdTRUE, 0) == 0);
}

static void loop_ticks(unsigned expected)
{
    TickType_t before = xTaskGetTickCount();
    app_loop();
    assert(xTaskGetTickCount() - before == expected);
    check_control();
}

int main(void)
{
    alarm(15); /* a lost notification otherwise hangs in the idle task */
    assert(xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED);
    now = UINT32_MAX - 2;
    app_boot();
    control = xTaskGetCurrentTaskHandle();
    assert(control && floors == 1);
    loop_ticks(0);
    now = 3;
    loop_ticks(6);
    now += 77;
    loop_ticks(32);
    loop_ticks(32);
    loop_ticks(13);
    loop_ticks(0);

    for (unsigned boot = 0; boot < 8; ++boot) {
        now = boot & 1 ? 0 : UINT32_MAX;
        TickType_t before = xTaskGetTickCount();
        app_boot(); /* discard any outstanding catch-up debt, reuse tasks */
        assert(floors == 1 && xTaskGetTickCount() == before);
        loop_ticks(0);
        for (unsigned i = 0; i < 32; ++i) {
            frame(0, 0);
            frame(1, 0);
            frame(97, 0);
            loop_ticks(0);
            frame(1, 1);
            frame(31, 1);
            frame(65, 4);
            loop_ticks(32);
            loop_ticks(16);
            loop_ticks(0);
        }
        now += 1000;
        loop_ticks(32);
    }
    assert(g1_lcd_stack_left() > 0 && g1_lcd_stack_left() < 65536);
    alarm(0);
    puts("rtos: ok");
    return 0;
}
