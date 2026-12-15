/* Input HAL - STUB.
 * The core UI already reads buttons via evdev (gpio-key overlay). To give a
 * module the keys, forward them from the core over the runner pipe. */
#include "hal_internal.h"
int hal_input_wait(fz_key_t *key, int timeout_ms) { (void)key; (void)timeout_ms; return -ENOSYS; }
