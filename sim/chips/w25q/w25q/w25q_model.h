/* Include shim for `wokwi-cli chip compile`: the compiler's include root is
 * the directory of the first source, but w25q_model.c includes
 * "w25q/w25q_model.h" (the host-test include root is sim/chips). */
#include "../w25q_model.h"
