// FabGL Emulator - FreeRTOS tasks
#pragma once

#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

struct EmuTask;
typedef struct EmuTask * TaskHandle_t;
typedef TaskHandle_t     xTaskHandle;
typedef void (*TaskFunction_t)(void *);

typedef enum {
  eRunning = 0,
  eReady,
  eBlocked,
  eSuspended,
  eDeleted,
  eInvalid
} eTaskState;

typedef enum {
  eNoAction = 0,
  eSetBits,
  eIncrement,
  eSetValueWithOverwrite,
  eSetValueWithoutOverwrite,
} eNotifyAction;

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t pxTaskCode, const char * pcName, uint32_t usStackDepth, void * pvParameters,
                                   UBaseType_t uxPriority, TaskHandle_t * pxCreatedTask, BaseType_t xCoreID);

static inline BaseType_t xTaskCreate(TaskFunction_t pxTaskCode, const char * pcName, uint32_t usStackDepth, void * pvParameters,
                                     UBaseType_t uxPriority, TaskHandle_t * pxCreatedTask)
{
  return xTaskCreatePinnedToCore(pxTaskCode, pcName, usStackDepth, pvParameters, uxPriority, pxCreatedTask, tskNO_AFFINITY);
}

void         vTaskDelete(TaskHandle_t xTaskToDelete);
void         vTaskDelay(TickType_t xTicksToDelay);
BaseType_t   xTaskDelayUntil(TickType_t * pxPreviousWakeTime, TickType_t xTimeIncrement);
#define      vTaskDelayUntil(prev, inc) ((void) xTaskDelayUntil((prev), (inc)))
TickType_t   xTaskGetTickCount(void);
TickType_t   xTaskGetTickCountFromISR(void);
void         vTaskSuspend(TaskHandle_t xTaskToSuspend);
void         vTaskResume(TaskHandle_t xTaskToResume);
BaseType_t   xTaskResumeFromISR(TaskHandle_t xTaskToResume);
void         vTaskSuspendAll(void);
BaseType_t   xTaskResumeAll(void);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
TaskHandle_t xTaskGetCurrentTaskHandleForCore(BaseType_t core);
TaskHandle_t xTaskGetIdleTaskHandleForCore(BaseType_t core);
char *       pcTaskGetName(TaskHandle_t xTaskToQuery);
#define      pcTaskGetTaskName pcTaskGetName
UBaseType_t  uxTaskGetStackHighWaterMark(TaskHandle_t xTask);
UBaseType_t  uxTaskPriorityGet(TaskHandle_t xTask);
void         vTaskPrioritySet(TaskHandle_t xTask, UBaseType_t uxNewPriority);
eTaskState   eTaskGetState(TaskHandle_t xTask);
BaseType_t   xTaskGetCoreID(TaskHandle_t xTask);
UBaseType_t  uxTaskGetNumberOfTasks(void);

// notifications (index 0 only)
BaseType_t   xTaskGenericNotify(TaskHandle_t xTaskToNotify, uint32_t ulValue, eNotifyAction eAction, uint32_t * pulPreviousNotificationValue);
uint32_t     ulTaskNotifyTake(BaseType_t xClearCountOnExit, TickType_t xTicksToWait);
BaseType_t   xTaskNotifyWait(uint32_t ulBitsToClearOnEntry, uint32_t ulBitsToClearOnExit, uint32_t * pulNotificationValue, TickType_t xTicksToWait);
BaseType_t   xTaskNotifyStateClear(TaskHandle_t xTask);
uint32_t     ulTaskNotifyValueClear(TaskHandle_t xTask, uint32_t ulBitsToClear);

#define xTaskNotifyGive(t)                          xTaskGenericNotify((t), 0, eIncrement, NULL)
#define vTaskNotifyGiveFromISR(t, woken)            ((void) xTaskGenericNotify((t), 0, eIncrement, NULL))
#define xTaskNotify(t, v, a)                        xTaskGenericNotify((t), (v), (a), NULL)
#define xTaskNotifyFromISR(t, v, a, woken)          xTaskGenericNotify((t), (v), (a), NULL)
#define xTaskNotifyAndQuery(t, v, a, prev)          xTaskGenericNotify((t), (v), (a), (prev))
#define xTaskNotifyAndQueryFromISR(t, v, a, prev, w) xTaskGenericNotify((t), (v), (a), (prev))

#ifdef __cplusplus
}
#endif
