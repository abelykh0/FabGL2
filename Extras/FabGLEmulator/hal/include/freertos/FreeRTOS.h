// FabGL Emulator - FreeRTOS API implemented on top of POSIX threads (macOS host)
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "sdkconfig.h"
#include "esp_attr.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int           BaseType_t;
typedef unsigned int  UBaseType_t;
typedef uint32_t      TickType_t;
typedef uint8_t       StackType_t;

#define pdFALSE               ((BaseType_t)0)
#define pdTRUE                ((BaseType_t)1)
#define pdFAIL                pdFALSE
#define pdPASS                pdTRUE
#define errQUEUE_EMPTY        ((BaseType_t)0)
#define errQUEUE_FULL         ((BaseType_t)0)

#define portMAX_DELAY         ((TickType_t)0xffffffffUL)
#define configTICK_RATE_HZ    1000
#define portTICK_PERIOD_MS    ((TickType_t)1000 / configTICK_RATE_HZ)
#define portTICK_RATE_MS      portTICK_PERIOD_MS
#define pdMS_TO_TICKS(ms)     ((TickType_t)(((uint64_t)(ms) * configTICK_RATE_HZ) / 1000))
#define pdTICKS_TO_MS(t)      ((TickType_t)(((uint64_t)(t) * 1000) / configTICK_RATE_HZ))
#define configMAX_PRIORITIES  25
#define configMINIMAL_STACK_SIZE 1024
#define tskIDLE_PRIORITY      0
#define tskNO_AFFINITY        0x7FFFFFFF
#define portNUM_PROCESSORS    2
#define configNUMBER_OF_CORES 2
#define portSTACK_TYPE        uint8_t
#define portBASE_TYPE         int
#define portBYTE_ALIGNMENT    8


// critical sections: one global recursive lock shared by all the critical sections and by the emulated interrupts
// (on the ESP32 a critical section disables the interrupts)

typedef struct {
  volatile uint32_t owner;
  volatile uint32_t count;
} portMUX_TYPE;

typedef portMUX_TYPE spinlock_t;

#define portMUX_INITIALIZER_UNLOCKED  { 0, 0 }
#define SPINLOCK_INITIALIZER          portMUX_INITIALIZER_UNLOCKED
#define portMUX_FREE_VAL              0

void emu_enterCritical(void);
void emu_exitCritical(void);
int  emu_inISR(void);
void emu_yield(void);

static inline void portMUX_INITIALIZE(portMUX_TYPE * mux) { mux->owner = 0; mux->count = 0; }
static inline void spinlock_initialize(spinlock_t * lock)  { lock->owner = 0; lock->count = 0; }

#define portENTER_CRITICAL(mux)         emu_enterCritical()
#define portEXIT_CRITICAL(mux)          emu_exitCritical()
#define portENTER_CRITICAL_ISR(mux)     emu_enterCritical()
#define portEXIT_CRITICAL_ISR(mux)      emu_exitCritical()
#define portENTER_CRITICAL_SAFE(mux)    emu_enterCritical()
#define portEXIT_CRITICAL_SAFE(mux)     emu_exitCritical()
#define taskENTER_CRITICAL(mux)         emu_enterCritical()
#define taskEXIT_CRITICAL(mux)          emu_exitCritical()
#define taskENTER_CRITICAL_ISR(mux)     emu_enterCritical()
#define taskEXIT_CRITICAL_ISR(mux)      emu_exitCritical()
#define portDISABLE_INTERRUPTS()        emu_enterCritical()
#define portENABLE_INTERRUPTS()         emu_exitCritical()
#define portSET_INTERRUPT_MASK_FROM_ISR()       (emu_enterCritical(), 0)
#define portCLEAR_INTERRUPT_MASK_FROM_ISR(x)    emu_exitCritical()
#define taskDISABLE_INTERRUPTS()        emu_enterCritical()
#define taskENABLE_INTERRUPTS()         emu_exitCritical()

#define portYIELD()                     emu_yield()
#define taskYIELD()                     emu_yield()
#define portYIELD_FROM_ISR(...)         do { } while (0)
#define portEND_SWITCHING_ISR(x)        do { } while (0)
#define portYIELD_WITHIN_API()          emu_yield()

BaseType_t xPortGetCoreID(void);
BaseType_t xPortInIsrContext(void);
static inline BaseType_t xPortCanYield(void) { return !emu_inISR(); }

#define configASSERT(x)                 do { } while (0)
#define portNOP()                       do { } while (0)

#ifdef __cplusplus
}
#endif
