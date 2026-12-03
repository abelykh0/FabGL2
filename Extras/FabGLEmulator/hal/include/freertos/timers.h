// FabGL Emulator - FreeRTOS software timers (callbacks run in the "Tmr Svc" thread)
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

struct EmuTimer;
typedef struct EmuTimer * TimerHandle_t;
typedef TimerHandle_t     xTimerHandle;
typedef void (*TimerCallbackFunction_t)(TimerHandle_t xTimer);

TimerHandle_t xTimerCreate(const char * pcTimerName, TickType_t xTimerPeriodInTicks, UBaseType_t uxAutoReload, void * pvTimerID, TimerCallbackFunction_t pxCallbackFunction);
BaseType_t    xTimerStart(TimerHandle_t xTimer, TickType_t xTicksToWait);
BaseType_t    xTimerStop(TimerHandle_t xTimer, TickType_t xTicksToWait);
BaseType_t    xTimerReset(TimerHandle_t xTimer, TickType_t xTicksToWait);
BaseType_t    xTimerChangePeriod(TimerHandle_t xTimer, TickType_t xNewPeriod, TickType_t xTicksToWait);
BaseType_t    xTimerDelete(TimerHandle_t xTimer, TickType_t xTicksToWait);
BaseType_t    xTimerIsTimerActive(TimerHandle_t xTimer);
TickType_t    xTimerGetPeriod(TimerHandle_t xTimer);
void *        pvTimerGetTimerID(TimerHandle_t xTimer);
void          vTimerSetTimerID(TimerHandle_t xTimer, void * pvNewID);
const char *  pcTimerGetName(TimerHandle_t xTimer);
void          vTimerSetReloadMode(TimerHandle_t xTimer, UBaseType_t uxAutoReload);

#define xTimerStartFromISR(t, w)            xTimerStart((t), 0)
#define xTimerStopFromISR(t, w)             xTimerStop((t), 0)
#define xTimerResetFromISR(t, w)            xTimerReset((t), 0)
#define xTimerChangePeriodFromISR(t, p, w)  xTimerChangePeriod((t), (p), 0)

#ifdef __cplusplus
}
#endif
