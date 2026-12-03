// FabGL Emulator - FreeRTOS semaphores and mutexes
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef QueueHandle_t SemaphoreHandle_t;
typedef QueueHandle_t xSemaphoreHandle;

SemaphoreHandle_t xSemaphoreCreateBinary(void);
SemaphoreHandle_t xSemaphoreCreateMutex(void);
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void);
SemaphoreHandle_t xSemaphoreCreateCounting(UBaseType_t uxMaxCount, UBaseType_t uxInitialCount);
void              vSemaphoreDelete(SemaphoreHandle_t xSemaphore);
BaseType_t        xSemaphoreTake(SemaphoreHandle_t xSemaphore, TickType_t xBlockTime);
BaseType_t        xSemaphoreGive(SemaphoreHandle_t xSemaphore);
BaseType_t        xSemaphoreTakeRecursive(SemaphoreHandle_t xMutex, TickType_t xBlockTime);
BaseType_t        xSemaphoreGiveRecursive(SemaphoreHandle_t xMutex);
UBaseType_t       uxSemaphoreGetCount(SemaphoreHandle_t xSemaphore);

#define xSemaphoreGiveFromISR(s, woken)   xSemaphoreGive(s)
#define xSemaphoreTakeFromISR(s, woken)   xSemaphoreTake((s), 0)
#define vSemaphoreCreateBinary(s)         do { (s) = xSemaphoreCreateBinary(); if (s) xSemaphoreGive(s); } while (0)

#ifdef __cplusplus
}
#endif
