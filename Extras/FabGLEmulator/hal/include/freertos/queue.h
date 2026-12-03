// FabGL Emulator - FreeRTOS queues (semaphores and mutexes are queues too)
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

struct EmuQueue;
typedef struct EmuQueue * QueueHandle_t;
typedef QueueHandle_t     xQueueHandle;
typedef QueueHandle_t     QueueSetHandle_t;

#define queueSEND_TO_BACK   0
#define queueSEND_TO_FRONT  1
#define queueOVERWRITE      2

QueueHandle_t xQueueCreate(UBaseType_t uxQueueLength, UBaseType_t uxItemSize);
void          vQueueDelete(QueueHandle_t xQueue);
BaseType_t    xQueueGenericSend(QueueHandle_t xQueue, const void * pvItemToQueue, TickType_t xTicksToWait, BaseType_t xCopyPosition);
BaseType_t    xQueueReceive(QueueHandle_t xQueue, void * pvBuffer, TickType_t xTicksToWait);
BaseType_t    xQueuePeek(QueueHandle_t xQueue, void * pvBuffer, TickType_t xTicksToWait);
BaseType_t    xQueueReset(QueueHandle_t xQueue);
UBaseType_t   uxQueueMessagesWaiting(QueueHandle_t xQueue);
UBaseType_t   uxQueueSpacesAvailable(QueueHandle_t xQueue);

#define xQueueSend(q, item, wait)                   xQueueGenericSend((q), (item), (wait), queueSEND_TO_BACK)
#define xQueueSendToBack(q, item, wait)             xQueueGenericSend((q), (item), (wait), queueSEND_TO_BACK)
#define xQueueSendToFront(q, item, wait)            xQueueGenericSend((q), (item), (wait), queueSEND_TO_FRONT)
#define xQueueOverwrite(q, item)                    xQueueGenericSend((q), (item), 0, queueOVERWRITE)
#define xQueueSendFromISR(q, item, woken)           xQueueGenericSend((q), (item), 0, queueSEND_TO_BACK)
#define xQueueSendToBackFromISR(q, item, woken)     xQueueGenericSend((q), (item), 0, queueSEND_TO_BACK)
#define xQueueSendToFrontFromISR(q, item, woken)    xQueueGenericSend((q), (item), 0, queueSEND_TO_FRONT)
#define xQueueOverwriteFromISR(q, item, woken)      xQueueGenericSend((q), (item), 0, queueOVERWRITE)
#define xQueueReceiveFromISR(q, buf, woken)         xQueueReceive((q), (buf), 0)
#define xQueuePeekFromISR(q, buf)                   xQueuePeek((q), (buf), 0)
#define uxQueueMessagesWaitingFromISR(q)            uxQueueMessagesWaiting(q)
#define xQueueIsQueueFullFromISR(q)                 (uxQueueSpacesAvailable(q) == 0)
#define xQueueIsQueueEmptyFromISR(q)                (uxQueueMessagesWaiting(q) == 0)

#ifdef __cplusplus
}
#endif
