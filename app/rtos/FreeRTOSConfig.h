#pragma once
/* Only CPU0 foreground code may enter the kernel. */
#define configUSE_PREEMPTION 0
#define configUSE_TIME_SLICING 0
#define configSUPPORT_STATIC_ALLOCATION 1
#define configSUPPORT_DYNAMIC_ALLOCATION 0
#define configUSE_TIMERS 0
#define configUSE_IDLE_HOOK 1
#define configUSE_TICK_HOOK 0
#define configUSE_TASK_NOTIFICATIONS 1
#define configUSE_16_BIT_TICKS 0
#define configTICK_RATE_HZ 1000u
#define configMAX_PRIORITIES 2
#define configMAX_TASK_NAME_LEN 8
#ifdef PLAT_HOST
#define configMINIMAL_STACK_SIZE 16384u
#else
#define configMINIMAL_STACK_SIZE 512u
#endif
#define INCLUDE_vTaskDelay 1
#define INCLUDE_xTaskDelayUntil 1
#define INCLUDE_vTaskSuspend 1
#define INCLUDE_xTaskGetCurrentTaskHandle 1
#define INCLUDE_xTaskGetSchedulerState 1
#define configASSERT(x) do { if (!(x)) g1_rtos_fault(); } while (0)
void g1_rtos_fault(void) __attribute__((noreturn));
