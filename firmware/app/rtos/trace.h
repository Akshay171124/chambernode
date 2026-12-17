#ifndef CHAMBERNODE_RTOS_TRACE_H
#define CHAMBERNODE_RTOS_TRACE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Context-switch trace hooks. `pin` is the GPIO number stored in the task's
 * application tag; 0 means "not traced" and the call does nothing. The pin
 * must already be configured as a SIO output. */
void cn_trace_switched_in(uint32_t pin);
void cn_trace_switched_out(uint32_t pin);

#ifdef __cplusplus
}
#endif

#endif
