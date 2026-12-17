#include "FreeRTOS.h"
#include "task.h"

/* Static allocation: the kernel asks the application for the idle task's TCB
 * and stack instead of allocating them. */
void vApplicationGetIdleTaskMemory(StaticTask_t **ppxIdleTaskTCBBuffer,
                                   StackType_t **ppxIdleTaskStackBuffer,
                                   configSTACK_DEPTH_TYPE *puxIdleTaskStackSize) {
  static StaticTask_t idle_tcb;
  static StackType_t idle_stack[configMINIMAL_STACK_SIZE];
  *ppxIdleTaskTCBBuffer = &idle_tcb;
  *ppxIdleTaskStackBuffer = idle_stack;
  *puxIdleTaskStackSize = configMINIMAL_STACK_SIZE;
}

/* Stack overflow (configCHECK_FOR_STACK_OVERFLOW 2): stop where a debugger or
 * the simulator can see it. */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName) {
  (void)xTask;
  (void)pcTaskName;
  __asm volatile("bkpt #0");
  for (;;) {
  }
}
