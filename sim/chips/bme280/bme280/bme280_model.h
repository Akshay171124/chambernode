/* Include shim for `wokwi-cli chip compile`: the compiler's include root is
 * the directory of the first source, but bme280_model.c includes
 * "bme280/bme280_model.h" (the host-test include root is sim/chips). */
#include "../bme280_model.h"
