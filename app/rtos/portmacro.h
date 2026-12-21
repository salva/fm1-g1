#pragma once
#include <stdint.h>
typedef uint32_t StackType_t;
typedef int32_t BaseType_t;
typedef uint32_t UBaseType_t;
typedef uint32_t TickType_t;
#define portMAX_DELAY UINT32_MAX
#define portSTACK_GROWTH (-1)
#define portBYTE_ALIGNMENT 8
#define portPOINTER_SIZE_TYPE uintptr_t
#define portTICK_PERIOD_MS 1u
#define portTICK_TYPE_IS_ATOMIC 1
#define portMEMORY_BARRIER() __asm__ volatile ("" ::: "memory")
void g1_enter(void);
void g1_exit(void);
void g1_yield(void);
#define portENTER_CRITICAL() g1_enter()
#define portEXIT_CRITICAL() g1_exit()
#define portDISABLE_INTERRUPTS() g1_enter()
#define portENABLE_INTERRUPTS() g1_exit()
#define portYIELD() g1_yield()
#define portTASK_FUNCTION_PROTO(name, arg) void name(void *arg)
#define portTASK_FUNCTION(name, arg) void name(void *arg)
