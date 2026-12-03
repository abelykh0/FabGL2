// FabGL Emulator - FreeRTOS implemented on POSIX threads.
//
// - every task is a pthread; priorities and core affinity are recorded but not enforced (the host runs the
//   threads in parallel, like the two ESP32 cores do);
// - critical sections (portENTER_CRITICAL...) and emulated interrupt handlers share one global recursive lock:
//   on the ESP32 a critical section masks the interrupts, here it keeps the interrupt handlers out;
// - blocking calls wait in slices so that vTaskDelete() of another task can end it at a safe point.

#include <mutex>
#include <condition_variable>
#include <thread>
#include <vector>
#include <map>
#include <list>
#include <string>
#include <atomic>
#include <chrono>
#include <algorithm>

#include <pthread.h>
#include <mach/mach.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/timers.h"

#include "emu_internal.h"


using Clock = std::chrono::steady_clock;

static Clock::time_point const s_bootTime = Clock::now();

static constexpr auto WAIT_SLICE = std::chrono::milliseconds(20);


///////////////////////////////////////////////////////////////////////////////////////////////////
// critical sections / interrupts

static std::recursive_mutex s_critical;
static thread_local int     t_inISR  = 0;
static thread_local int     t_coreID = -1;


extern "C" void emu_enterCritical(void)
{
  s_critical.lock();
}


extern "C" void emu_exitCritical(void)
{
  s_critical.unlock();
}


extern "C" int emu_inISR(void)
{
  return t_inISR;
}


extern "C" void emu_yield(void)
{
  std::this_thread::yield();
}


void emu_runISR(void (*handler)(void *), void * arg, int core)
{
  int prevCore = t_coreID;
  t_coreID = core;
  ++t_inISR;
  s_critical.lock();
  handler(arg);
  s_critical.unlock();
  --t_inISR;
  t_coreID = prevCore;
}


void emu_setThreadCore(int core)
{
  t_coreID = core;
}


extern "C" BaseType_t xPortInIsrContext(void)
{
  return t_inISR ? pdTRUE : pdFALSE;
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// tasks

struct EmuTask {
  std::string             name;
  TaskFunction_t          func       = nullptr;
  void *                  arg        = nullptr;
  UBaseType_t             priority   = 0;
  BaseType_t              core       = tskNO_AFFINITY;
  uint32_t                stackSize  = 0;
  pthread_t               thread     = nullptr;
  mach_port_t             machThread = MACH_PORT_NULL;
  bool                    adopted    = false;   // thread not created by xTaskCreate (main thread, device threads...)

  std::mutex              mutex;
  std::condition_variable cv;
  uint32_t                notifyValue   = 0;
  bool                    notifyPending = false;
  bool                    selfSuspended = false;
  bool                    resumeRequest = false;

  std::atomic<bool>       deleteRequest { false };
  std::atomic<bool>       exited        { false };
  std::atomic<bool>       machSuspended { false };
  std::atomic<bool>       reachedBlock  { false };   // the task called a blocking primitive (or ended)
};


static std::mutex             s_tasksMutex;
static std::list<EmuTask *>   s_tasks;
static thread_local EmuTask * t_currentTask = nullptr;


static EmuTask * currentTask()
{
  if (!t_currentTask) {
    // a thread not created by xTaskCreate(): adopt it
    auto task = new EmuTask;
    char name[64] = "thread";
    pthread_getname_np(pthread_self(), name, sizeof(name));
    task->name       = name;
    task->thread     = pthread_self();
    task->machThread = pthread_mach_thread_np(pthread_self());
    task->adopted    = true;
    std::lock_guard<std::mutex> lock(s_tasksMutex);
    s_tasks.push_back(task);
    t_currentTask = task;
  }
  return t_currentTask;
}


static void removeTask(EmuTask * task)
{
  std::lock_guard<std::mutex> lock(s_tasksMutex);
  s_tasks.remove(task);
}


static bool taskExists(EmuTask * task)
{
  std::lock_guard<std::mutex> lock(s_tasksMutex);
  return std::find(s_tasks.begin(), s_tasks.end(), task) != s_tasks.end();
}


// FreeRTOS switches at once to a new task with a higher priority: the creator continues only when the new task
// blocks. Applications rely on it (e.g. passing a pointer to a local variable as task parameter, read by the
// task before its first blocking call). xTaskCreate() emulates this waiting for the first blocking call.
static std::mutex              s_blockMutex;
static std::condition_variable s_blockCV;

static void signalBlocking()
{
  auto task = t_currentTask;
  if (task && !task->reachedBlock) {
    {
      std::lock_guard<std::mutex> lock(s_blockMutex);
      task->reachedBlock = true;
    }
    s_blockCV.notify_all();
  }
}


[[noreturn]] static void exitCurrentTask()
{
  auto task = t_currentTask;
  signalBlocking();
  if (task) {
    task->exited = true;
    removeTask(task);
    // the EmuTask object is leaked on purpose: handles may still be referenced by the application
  }
  pthread_exit(nullptr);
}


// called by every blocking primitive (without locks held): ends the task if another task deleted it
static void checkDeleteRequest()
{
  signalBlocking();
  auto task = t_currentTask;
  if (task && task->deleteRequest && !t_inISR)
    exitCurrentTask();
}


static Clock::time_point deadlineFor(TickType_t ticks)
{
  if (ticks == portMAX_DELAY)
    return Clock::time_point::max();
  return Clock::now() + std::chrono::milliseconds(pdTICKS_TO_MS(ticks));
}


// waits on "cv" until pred() is true or the deadline expires; checks the delete requests between slices.
// "lock" must be locked. Returns pred() result.
template <typename Pred>
static bool waitFor(std::unique_lock<std::mutex> & lock, std::condition_variable & cv, Clock::time_point deadline, Pred pred)
{
  if (!pred())
    signalBlocking();
  while (!pred()) {
    auto now = Clock::now();
    if (now >= deadline)
      return false;
    auto slice = std::min<Clock::duration>(deadline - now, WAIT_SLICE);
    cv.wait_for(lock, slice);
    if (t_currentTask && t_currentTask->deleteRequest && !t_inISR) {
      lock.unlock();
      exitCurrentTask();
    }
  }
  return true;
}


static void * taskThreadEntry(void * param)
{
  auto task = (EmuTask *) param;
  t_currentTask = task;
  t_coreID      = task->core == tskNO_AFFINITY ? 0 : task->core;
  task->machThread = pthread_mach_thread_np(pthread_self());
  pthread_setname_np(task->name.c_str());
  task->func(task->arg);
  // returning from a task function is not allowed by FreeRTOS: behave like vTaskDelete(NULL)
  exitCurrentTask();
}


extern "C" BaseType_t xTaskCreatePinnedToCore(TaskFunction_t pxTaskCode, const char * pcName, uint32_t usStackDepth, void * pvParameters,
                                              UBaseType_t uxPriority, TaskHandle_t * pxCreatedTask, BaseType_t xCoreID)
{
  auto task = new EmuTask;
  task->name      = pcName ? pcName : "task";
  task->func      = pxTaskCode;
  task->arg       = pvParameters;
  task->priority  = uxPriority;
  task->core      = xCoreID;
  task->stackSize = usStackDepth;

  {
    std::lock_guard<std::mutex> lock(s_tasksMutex);
    s_tasks.push_back(task);
  }

  // host code needs more stack than Xtensa code (64 bit pointers, no register windows)
  size_t stack = std::max<size_t>((size_t) usStackDepth * 8, 1024 * 1024);
  stack = (stack + 16383) & ~(size_t)16383;

  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, stack);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  // the handle must be valid before the task runs (the task may use it immediately)
  if (pxCreatedTask)
    *pxCreatedTask = task;
  int r = pthread_create(&task->thread, &attr, taskThreadEntry, task);
  pthread_attr_destroy(&attr);
  if (r != 0) {
    removeTask(task);
    if (pxCreatedTask)
      *pxCreatedTask = nullptr;
    return pdFAIL;
  }

  // preemption by a higher priority task (see signalBlocking())
  auto creator = t_currentTask;
  if (creator && !creator->adopted && !t_inISR && uxPriority > creator->priority) {
    std::unique_lock<std::mutex> lock(s_blockMutex);
    s_blockCV.wait_for(lock, std::chrono::milliseconds(100), [&] { return task->reachedBlock.load(); });
  }

  return pdPASS;
}


extern "C" void vTaskDelete(TaskHandle_t xTaskToDelete)
{
  auto self = currentTask();
  if (xTaskToDelete == nullptr || xTaskToDelete == self)
    exitCurrentTask();

  auto task = xTaskToDelete;
  if (!taskExists(task))
    return;
  task->deleteRequest = true;
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    task->resumeRequest = true;
  }
  task->cv.notify_all();
  if (task->machSuspended.exchange(false))
    thread_resume(task->machThread);
  // gives the task the chance to reach a safe point (any blocking call)
  for (int i = 0; i < 25 && !task->exited; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
  if (!task->exited) {
    // busy task (never blocks): stop it forever
    if (task->machThread != MACH_PORT_NULL) {
      task->machSuspended = true;
      thread_suspend(task->machThread);
    }
    removeTask(task);
  }
}


extern "C" void vTaskDelay(TickType_t xTicksToDelay)
{
  checkDeleteRequest();
  if (xTicksToDelay == 0) {
    std::this_thread::yield();
    return;
  }
  auto deadline = Clock::now() + std::chrono::milliseconds(pdTICKS_TO_MS(xTicksToDelay));
  while (true) {
    auto now = Clock::now();
    if (now >= deadline)
      break;
    std::this_thread::sleep_for(std::min<Clock::duration>(deadline - now, WAIT_SLICE));
    checkDeleteRequest();
  }
}


extern "C" TickType_t xTaskGetTickCount(void)
{
  return (TickType_t) std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - s_bootTime).count();
}


extern "C" TickType_t xTaskGetTickCountFromISR(void)
{
  return xTaskGetTickCount();
}


extern "C" BaseType_t xTaskDelayUntil(TickType_t * pxPreviousWakeTime, TickType_t xTimeIncrement)
{
  TickType_t wake = *pxPreviousWakeTime + xTimeIncrement;
  TickType_t now  = xTaskGetTickCount();
  *pxPreviousWakeTime = wake;
  if ((int32_t)(wake - now) > 0) {
    vTaskDelay(wake - now);
    return pdTRUE;
  }
  checkDeleteRequest();
  return pdFALSE;
}


extern "C" void vTaskSuspend(TaskHandle_t xTaskToSuspend)
{
  auto self = currentTask();
  if (xTaskToSuspend == nullptr || xTaskToSuspend == self) {
    std::unique_lock<std::mutex> lock(self->mutex);
    self->selfSuspended = true;
    self->resumeRequest = false;
    waitFor(lock, self->cv, Clock::time_point::max(), [&] { return self->resumeRequest; });
    self->selfSuspended = false;
    self->resumeRequest = false;
  } else {
    auto task = xTaskToSuspend;
    if (taskExists(task) && task->machThread != MACH_PORT_NULL && !task->machSuspended.exchange(true))
      thread_suspend(task->machThread);
  }
}


extern "C" void vTaskResume(TaskHandle_t xTaskToResume)
{
  auto task = xTaskToResume;
  if (!task || !taskExists(task))
    return;
  if (task->machSuspended.exchange(false))
    thread_resume(task->machThread);
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    if (task->selfSuspended)
      task->resumeRequest = true;
  }
  task->cv.notify_all();
}


extern "C" BaseType_t xTaskResumeFromISR(TaskHandle_t xTaskToResume)
{
  vTaskResume(xTaskToResume);
  return pdFALSE;
}


extern "C" void vTaskSuspendAll(void)
{
  s_critical.lock();
}


extern "C" BaseType_t xTaskResumeAll(void)
{
  s_critical.unlock();
  return pdFALSE;
}


extern "C" TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
  return currentTask();
}


extern "C" TaskHandle_t xTaskGetCurrentTaskHandleForCore(BaseType_t core)
{
  return currentTask();
}


extern "C" TaskHandle_t xTaskGetIdleTaskHandleForCore(BaseType_t core)
{
  static EmuTask idle[2];
  idle[0].name = "IDLE0";
  idle[1].name = "IDLE1";
  return &idle[core & 1];
}


extern "C" char * pcTaskGetName(TaskHandle_t xTaskToQuery)
{
  auto task = xTaskToQuery ? xTaskToQuery : currentTask();
  return (char *) task->name.c_str();
}


extern "C" UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t xTask)
{
  auto task = xTask ? xTask : currentTask();
  return task->stackSize ? task->stackSize / 2 : 4096;
}


extern "C" UBaseType_t uxTaskPriorityGet(TaskHandle_t xTask)
{
  auto task = xTask ? xTask : currentTask();
  return task->priority;
}


extern "C" void vTaskPrioritySet(TaskHandle_t xTask, UBaseType_t uxNewPriority)
{
  auto task = xTask ? xTask : currentTask();
  task->priority = uxNewPriority;
}


extern "C" eTaskState eTaskGetState(TaskHandle_t xTask)
{
  auto task = xTask;
  if (task == currentTask())
    return eRunning;
  if (!taskExists(task) || task->exited)
    return eDeleted;
  if (task->machSuspended || task->selfSuspended)
    return eSuspended;
  return eBlocked;
}


extern "C" BaseType_t xTaskGetCoreID(TaskHandle_t xTask)
{
  auto task = xTask ? xTask : currentTask();
  return task->core;
}


extern "C" BaseType_t xPortGetCoreID(void)
{
  if (t_coreID >= 0)
    return t_coreID;
  return 1;
}


extern "C" UBaseType_t uxTaskGetNumberOfTasks(void)
{
  std::lock_guard<std::mutex> lock(s_tasksMutex);
  return (UBaseType_t) s_tasks.size();
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// task notifications

extern "C" BaseType_t xTaskGenericNotify(TaskHandle_t xTaskToNotify, uint32_t ulValue, eNotifyAction eAction, uint32_t * pulPreviousNotificationValue)
{
  auto task = xTaskToNotify;
  if (!task)
    return pdFAIL;
  BaseType_t ret = pdPASS;
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    if (pulPreviousNotificationValue)
      *pulPreviousNotificationValue = task->notifyValue;
    switch (eAction) {
      case eSetBits:
        task->notifyValue |= ulValue;
        break;
      case eIncrement:
        ++task->notifyValue;
        break;
      case eSetValueWithOverwrite:
        task->notifyValue = ulValue;
        break;
      case eSetValueWithoutOverwrite:
        if (task->notifyPending)
          ret = pdFAIL;
        else
          task->notifyValue = ulValue;
        break;
      case eNoAction:
        break;
    }
    task->notifyPending = true;
  }
  task->cv.notify_all();
  return ret;
}


extern "C" uint32_t ulTaskNotifyTake(BaseType_t xClearCountOnExit, TickType_t xTicksToWait)
{
  auto self = currentTask();
  std::unique_lock<std::mutex> lock(self->mutex);
  waitFor(lock, self->cv, deadlineFor(xTicksToWait), [&] { return self->notifyValue != 0; });
  uint32_t value = self->notifyValue;
  if (value) {
    if (xClearCountOnExit)
      self->notifyValue = 0;
    else
      --self->notifyValue;
  }
  self->notifyPending = false;
  return value;
}


extern "C" BaseType_t xTaskNotifyWait(uint32_t ulBitsToClearOnEntry, uint32_t ulBitsToClearOnExit, uint32_t * pulNotificationValue, TickType_t xTicksToWait)
{
  auto self = currentTask();
  std::unique_lock<std::mutex> lock(self->mutex);
  if (!self->notifyPending)
    self->notifyValue &= ~ulBitsToClearOnEntry;
  bool got = waitFor(lock, self->cv, deadlineFor(xTicksToWait), [&] { return self->notifyPending; });
  if (pulNotificationValue)
    *pulNotificationValue = self->notifyValue;
  if (got)
    self->notifyValue &= ~ulBitsToClearOnExit;
  self->notifyPending = false;
  return got ? pdTRUE : pdFALSE;
}


extern "C" BaseType_t xTaskNotifyStateClear(TaskHandle_t xTask)
{
  auto task = xTask ? xTask : currentTask();
  std::lock_guard<std::mutex> lock(task->mutex);
  bool was = task->notifyPending;
  task->notifyPending = false;
  return was ? pdTRUE : pdFALSE;
}


extern "C" uint32_t ulTaskNotifyValueClear(TaskHandle_t xTask, uint32_t ulBitsToClear)
{
  auto task = xTask ? xTask : currentTask();
  std::lock_guard<std::mutex> lock(task->mutex);
  uint32_t v = task->notifyValue;
  task->notifyValue &= ~ulBitsToClear;
  return v;
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// queues, semaphores, mutexes

enum class QueueKind { Queue, Binary, Counting, Mutex, RecursiveMutex };

struct EmuQueue {
  QueueKind               kind;
  UBaseType_t             length;
  UBaseType_t             itemSize;
  std::vector<uint8_t>    storage;
  UBaseType_t             head  = 0;   // index of the first item
  UBaseType_t             count = 0;   // items (or semaphore count)
  EmuTask *               owner = nullptr;
  int                     recursion = 0;
  std::mutex              mutex;
  std::condition_variable cvNotEmpty;
  std::condition_variable cvNotFull;
};


static EmuQueue * newQueue(QueueKind kind, UBaseType_t length, UBaseType_t itemSize)
{
  auto q = new EmuQueue;
  q->kind     = kind;
  q->length   = length;
  q->itemSize = itemSize;
  q->storage.resize((size_t) length * itemSize);
  return q;
}


extern "C" QueueHandle_t xQueueCreate(UBaseType_t uxQueueLength, UBaseType_t uxItemSize)
{
  return newQueue(QueueKind::Queue, uxQueueLength, uxItemSize);
}


extern "C" void vQueueDelete(QueueHandle_t xQueue)
{
  // leaked on purpose: another thread may still be waiting on it (FreeRTOS forbids it anyway)
  if (xQueue) {
    std::lock_guard<std::mutex> lock(xQueue->mutex);
    xQueue->count = 0;
  }
}


extern "C" BaseType_t xQueueGenericSend(QueueHandle_t q, const void * pvItemToQueue, TickType_t xTicksToWait, BaseType_t xCopyPosition)
{
  if (!q)
    return pdFAIL;
  std::unique_lock<std::mutex> lock(q->mutex);
  if (xCopyPosition == queueOVERWRITE) {
    // only for queues of length 1
    q->head  = 0;
    q->count = 1;
    if (q->itemSize)
      memcpy(q->storage.data(), pvItemToQueue, q->itemSize);
  } else {
    if (q->count >= q->length) {
      if (xTicksToWait == 0 || emu_inISR())
        return errQUEUE_FULL;
      if (!waitFor(lock, q->cvNotFull, deadlineFor(xTicksToWait), [&] { return q->count < q->length; }))
        return errQUEUE_FULL;
    }
    if (q->itemSize) {
      UBaseType_t pos;
      if (xCopyPosition == queueSEND_TO_FRONT) {
        q->head = (q->head + q->length - 1) % q->length;
        pos = q->head;
      } else
        pos = (q->head + q->count) % q->length;
      memcpy(q->storage.data() + (size_t) pos * q->itemSize, pvItemToQueue, q->itemSize);
    }
    ++q->count;
  }
  lock.unlock();
  q->cvNotEmpty.notify_all();
  return pdPASS;
}


static BaseType_t queueReceive(QueueHandle_t q, void * pvBuffer, TickType_t xTicksToWait, bool peek)
{
  if (!q)
    return pdFAIL;
  std::unique_lock<std::mutex> lock(q->mutex);
  if (q->count == 0) {
    if (xTicksToWait == 0 || emu_inISR())
      return pdFALSE;
    if (!waitFor(lock, q->cvNotEmpty, deadlineFor(xTicksToWait), [&] { return q->count > 0; }))
      return pdFALSE;
  }
  if (q->itemSize && pvBuffer)
    memcpy(pvBuffer, q->storage.data() + (size_t) q->head * q->itemSize, q->itemSize);
  if (!peek) {
    q->head = (q->head + 1) % std::max<UBaseType_t>(q->length, 1);
    --q->count;
    lock.unlock();
    q->cvNotFull.notify_all();
  }
  return pdTRUE;
}


extern "C" BaseType_t xQueueReceive(QueueHandle_t xQueue, void * pvBuffer, TickType_t xTicksToWait)
{
  return queueReceive(xQueue, pvBuffer, xTicksToWait, false);
}


extern "C" BaseType_t xQueuePeek(QueueHandle_t xQueue, void * pvBuffer, TickType_t xTicksToWait)
{
  return queueReceive(xQueue, pvBuffer, xTicksToWait, true);
}


extern "C" BaseType_t xQueueReset(QueueHandle_t q)
{
  if (q) {
    {
      std::lock_guard<std::mutex> lock(q->mutex);
      q->head  = 0;
      q->count = 0;
    }
    q->cvNotFull.notify_all();
  }
  return pdPASS;
}


extern "C" UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q)
{
  if (!q)
    return 0;
  std::lock_guard<std::mutex> lock(q->mutex);
  return q->count;
}


extern "C" UBaseType_t uxQueueSpacesAvailable(QueueHandle_t q)
{
  if (!q)
    return 0;
  std::lock_guard<std::mutex> lock(q->mutex);
  return q->length - q->count;
}


extern "C" SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
  return newQueue(QueueKind::Binary, 1, 0);
}


extern "C" SemaphoreHandle_t xSemaphoreCreateCounting(UBaseType_t uxMaxCount, UBaseType_t uxInitialCount)
{
  auto q = newQueue(QueueKind::Counting, uxMaxCount, 0);
  q->count = uxInitialCount;
  return q;
}


extern "C" SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
  auto q = newQueue(QueueKind::Mutex, 1, 0);
  q->count = 1;
  return q;
}


extern "C" SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void)
{
  auto q = newQueue(QueueKind::RecursiveMutex, 1, 0);
  q->count = 1;
  return q;
}


extern "C" void vSemaphoreDelete(SemaphoreHandle_t xSemaphore)
{
  vQueueDelete(xSemaphore);
}


extern "C" BaseType_t xSemaphoreTake(SemaphoreHandle_t q, TickType_t xBlockTime)
{
  if (!q)
    return pdFAIL;
  if (q->kind == QueueKind::RecursiveMutex)
    return xSemaphoreTakeRecursive(q, xBlockTime);
  std::unique_lock<std::mutex> lock(q->mutex);
  if (q->count == 0) {
    if (xBlockTime == 0 || emu_inISR())
      return pdFALSE;
    if (!waitFor(lock, q->cvNotEmpty, deadlineFor(xBlockTime), [&] { return q->count > 0; }))
      return pdFALSE;
  }
  --q->count;
  if (q->kind == QueueKind::Mutex)
    q->owner = t_inISR ? nullptr : currentTask();
  return pdTRUE;
}


extern "C" BaseType_t xSemaphoreGive(SemaphoreHandle_t q)
{
  if (!q)
    return pdFAIL;
  if (q->kind == QueueKind::RecursiveMutex)
    return xSemaphoreGiveRecursive(q);
  {
    std::lock_guard<std::mutex> lock(q->mutex);
    if (q->count >= q->length)
      return pdFALSE;
    ++q->count;
    q->owner = nullptr;
  }
  q->cvNotEmpty.notify_all();
  return pdTRUE;
}


extern "C" BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t q, TickType_t xBlockTime)
{
  if (!q)
    return pdFAIL;
  auto self = currentTask();
  std::unique_lock<std::mutex> lock(q->mutex);
  if (q->owner == self && q->recursion > 0) {
    ++q->recursion;
    return pdTRUE;
  }
  if (q->count == 0) {
    if (xBlockTime == 0)
      return pdFALSE;
    if (!waitFor(lock, q->cvNotEmpty, deadlineFor(xBlockTime), [&] { return q->count > 0; }))
      return pdFALSE;
  }
  q->count     = 0;
  q->owner     = self;
  q->recursion = 1;
  return pdTRUE;
}


extern "C" BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t q)
{
  if (!q)
    return pdFAIL;
  {
    std::lock_guard<std::mutex> lock(q->mutex);
    if (q->owner != currentTask() || q->recursion == 0)
      return pdFALSE;
    if (--q->recursion > 0)
      return pdTRUE;
    q->owner = nullptr;
    q->count = 1;
  }
  q->cvNotEmpty.notify_all();
  return pdTRUE;
}


extern "C" UBaseType_t uxSemaphoreGetCount(SemaphoreHandle_t q)
{
  return uxQueueMessagesWaiting(q);
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// software timers (callbacks run in the timer service thread, like FreeRTOS "Tmr Svc")

struct EmuTimer {
  std::string             name;
  TickType_t              period;
  bool                    autoReload;
  void *                  id;
  TimerCallbackFunction_t callback;
  bool                    active   = false;
  bool                    deleted  = false;
  Clock::time_point       expiry;
};


static std::mutex                s_timersMutex;
static std::condition_variable   s_timersCV;
static std::vector<EmuTimer *>   s_timers;
static bool                      s_timerThreadStarted = false;
static EmuTimer *                s_runningTimer = nullptr;


static void timerServiceTask(void *)
{
  std::unique_lock<std::mutex> lock(s_timersMutex);
  while (true) {
    auto now = Clock::now();
    EmuTimer * due = nullptr;
    auto next = Clock::time_point::max();
    for (auto t : s_timers) {
      if (t->active && !t->deleted) {
        if (t->expiry <= now && (!due || t->expiry < due->expiry))
          due = t;
        next = std::min(next, t->expiry);
      }
    }
    if (due) {
      if (due->autoReload) {
        due->expiry += std::chrono::milliseconds(pdTICKS_TO_MS(std::max<TickType_t>(due->period, 1)));
        if (due->expiry < now)  // too late (debugger, sleep...): don't run the missed periods
          due->expiry = now + std::chrono::milliseconds(pdTICKS_TO_MS(std::max<TickType_t>(due->period, 1)));
      } else
        due->active = false;
      s_runningTimer = due;
      lock.unlock();
      due->callback(due);
      lock.lock();
      s_runningTimer = nullptr;
      s_timersCV.notify_all();
      continue;
    }
    if (next == Clock::time_point::max())
      s_timersCV.wait(lock);
    else
      s_timersCV.wait_until(lock, next);
  }
}


static void startTimerService()
{
  if (!s_timerThreadStarted) {
    s_timerThreadStarted = true;
    xTaskCreatePinnedToCore(timerServiceTask, "Tmr Svc", 8192, nullptr, 1, nullptr, 0);
  }
}


extern "C" TimerHandle_t xTimerCreate(const char * pcTimerName, TickType_t xTimerPeriodInTicks, UBaseType_t uxAutoReload, void * pvTimerID, TimerCallbackFunction_t pxCallbackFunction)
{
  auto t = new EmuTimer;
  t->name       = pcTimerName ? pcTimerName : "";
  t->period     = xTimerPeriodInTicks;
  t->autoReload = uxAutoReload;
  t->id         = pvTimerID;
  t->callback   = pxCallbackFunction;
  std::lock_guard<std::mutex> lock(s_timersMutex);
  startTimerService();
  s_timers.push_back(t);
  return t;
}


static void timerArm(EmuTimer * t)
{
  t->active = true;
  t->expiry = Clock::now() + std::chrono::milliseconds(pdTICKS_TO_MS(std::max<TickType_t>(t->period, 1)));
}


extern "C" BaseType_t xTimerStart(TimerHandle_t xTimer, TickType_t)
{
  if (!xTimer)
    return pdFAIL;
  std::lock_guard<std::mutex> lock(s_timersMutex);
  timerArm(xTimer);
  s_timersCV.notify_all();
  return pdPASS;
}


extern "C" BaseType_t xTimerReset(TimerHandle_t xTimer, TickType_t t)
{
  return xTimerStart(xTimer, t);
}


extern "C" BaseType_t xTimerStop(TimerHandle_t xTimer, TickType_t)
{
  if (!xTimer)
    return pdFAIL;
  std::lock_guard<std::mutex> lock(s_timersMutex);
  xTimer->active = false;
  s_timersCV.notify_all();
  return pdPASS;
}


extern "C" BaseType_t xTimerChangePeriod(TimerHandle_t xTimer, TickType_t xNewPeriod, TickType_t)
{
  if (!xTimer)
    return pdFAIL;
  std::lock_guard<std::mutex> lock(s_timersMutex);
  xTimer->period = xNewPeriod;
  timerArm(xTimer);
  s_timersCV.notify_all();
  return pdPASS;
}


extern "C" BaseType_t xTimerDelete(TimerHandle_t xTimer, TickType_t)
{
  if (!xTimer)
    return pdFAIL;
  std::unique_lock<std::mutex> lock(s_timersMutex);
  xTimer->active  = false;
  xTimer->deleted = true;
  // wait the end of the callback (unless called from the callback itself)
  if (s_runningTimer == xTimer && t_currentTask && t_currentTask->name != "Tmr Svc")
    s_timersCV.wait_for(lock, std::chrono::milliseconds(500), [&] { return s_runningTimer != xTimer; });
  s_timers.erase(std::remove(s_timers.begin(), s_timers.end(), xTimer), s_timers.end());
  s_timersCV.notify_all();
  // the EmuTimer object is leaked on purpose: a stale handle must stay readable
  return pdPASS;
}


extern "C" BaseType_t xTimerIsTimerActive(TimerHandle_t xTimer)
{
  std::lock_guard<std::mutex> lock(s_timersMutex);
  return xTimer && xTimer->active ? pdTRUE : pdFALSE;
}


extern "C" TickType_t xTimerGetPeriod(TimerHandle_t xTimer)
{
  return xTimer->period;
}


extern "C" void * pvTimerGetTimerID(TimerHandle_t xTimer)
{
  return xTimer->id;
}


extern "C" void vTimerSetTimerID(TimerHandle_t xTimer, void * pvNewID)
{
  xTimer->id = pvNewID;
}


extern "C" const char * pcTimerGetName(TimerHandle_t xTimer)
{
  return xTimer->name.c_str();
}


extern "C" void vTimerSetReloadMode(TimerHandle_t xTimer, UBaseType_t uxAutoReload)
{
  std::lock_guard<std::mutex> lock(s_timersMutex);
  xTimer->autoReload = uxAutoReload;
}
