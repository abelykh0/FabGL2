// FabGL Emulator - section attributes are meaningless on the host
#pragma once

#define IRAM_ATTR
#define DRAM_ATTR
#define DRAM_STR(s)              (s)
#define RTC_DATA_ATTR
#define RTC_NOINIT_ATTR
#define RTC_FAST_ATTR
#define RTC_SLOW_ATTR
#define EXT_RAM_ATTR
#define EXT_RAM_BSS_ATTR
#define EXT_RAM_NOINIT_ATTR
#define NOINIT_ATTR
#define WORD_ALIGNED_ATTR        __attribute__((aligned(4)))
#define DMA_ATTR                 WORD_ALIGNED_ATTR
#define FORCE_INLINE_ATTR        static inline __attribute__((always_inline))
#define NOINLINE_ATTR            __attribute__((noinline))
#define IRAM_BSS_ATTR
#define IRAM_DATA_ATTR
#define COREDUMP_DRAM_ATTR
#define __NOINIT_ATTR
#define ESP_ATTR_ALWAYS_INLINE   __attribute__((always_inline))
