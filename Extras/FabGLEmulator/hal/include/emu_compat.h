// FabGL Emulator - forced include (-include emu_compat.h) for every source of the library and of the examples.
// Declares the few non standard libc functions of newlib used by the sources.
#pragma once

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

char * itoa(int value, char * str, int base);
char * utoa(unsigned value, char * str, int base);
char * ltoa(long value, char * str, int base);
char * ultoa(unsigned long value, char * str, int base);

#ifdef __cplusplus
}
#endif

// newlib + the ESP-IDF headers include <algorithm> transitively (std::min/std::max used without it)
#ifdef __cplusplus
#include <algorithm>
#endif
