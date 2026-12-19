#ifndef CHAMBERNODE_FREERTOSCONFIG_H
#define CHAMBERNODE_FREERTOSCONFIG_H

/* FreeRTOS kernel configuration for the RP2040 port (single core, static
 * allocation only: no heap_N.c is linked). */

#define configNUMBER_OF_CORES 1
#define configTICK_CORE 0
#define configUSE_PREEMPTION 1
#define configUSE_TIME_SLICING 1
#define configTICK_RATE_HZ 1000
#define configMAX_PRIORITIES 8
#define configMINIMAL_STACK_SIZE 256
#define configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS
#define configUSE_IDLE_HOOK 0
#define configUSE_TICK_HOOK 0
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0

#define configUSE_MUTEXES 1
#define configUSE_RECURSIVE_MUTEXES 0
#define configUSE_COUNTING_SEMAPHORES 1
#define configUSE_TASK_NOTIFICATIONS 1
#define configUSE_APPLICATION_TASK_TAG 1
#define configUSE_TIMERS 0

#define configSUPPORT_STATIC_ALLOCATION 1
#define configSUPPORT_DYNAMIC_ALLOCATION 0

#define configSUPPORT_PICO_SYNC_INTEROP 0
#define configSUPPORT_PICO_TIME_INTEROP 0

#define INCLUDE_vTaskDelayUntil 1
#define INCLUDE_vTaskDelay 1
#define INCLUDE_xTaskGetSchedulerState 1

#define configCHECK_FOR_STACK_OVERFLOW 2
#define configASSERT(x) do { if (!(x)) { __asm volatile("bkpt #0"); for (;;) {} } } while (0)

#if defined(CHAMBERNODE_TRACE) && CHAMBERNODE_TRACE
#ifndef __ASSEMBLER__
#include <stdint.h>
void cn_trace_switched_in(uint32_t pin);
void cn_trace_switched_out(uint32_t pin);
#endif
#define traceTASK_SWITCHED_IN() cn_trace_switched_in((uint32_t)(uintptr_t)pxCurrentTCB->pxTaskTag)
#define traceTASK_SWITCHED_OUT() cn_trace_switched_out((uint32_t)(uintptr_t)pxCurrentTCB->pxTaskTag)
#endif

#endif
