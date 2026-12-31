// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Just enough of the RTOS for the host test of the full image's board files. The test counts the locks.
#ifndef HD2_TEST_RTOS_H
#define HD2_TEST_RTOS_H
#include <stdint.h>
#include <stdlib.h>
#define pvPortMalloc malloc
#define vPortFree free
typedef void *SemaphoreHandle_t;
typedef void *TaskHandle_t;
#define portMAX_DELAY 0xffffffffu
#define taskSCHEDULER_RUNNING 2
#define xTaskGetSchedulerState() taskSCHEDULER_RUNNING
#define configMAX_PRIORITIES 8
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
typedef uint32_t TickType_t;
void test_task_delay(uint32_t ms);
#define vTaskDelay(ticks) test_task_delay(ticks)
// The RF task's notifications: bits, and a wait that lets time pass
enum { eSetBits };
int test_notify_wait(uint32_t *bits, uint32_t ms);
void test_notify_bits(TaskHandle_t task, uint32_t bits);
#define xTaskNotifyWait(in, out, bits, wait) test_notify_wait(bits, wait)
#define xTaskNotifyFromISR(task, bits, how, woken) ((void)(woken), test_notify_bits(task, bits))
#define xTaskNotify(task, bits, how) test_notify_bits(task, bits)
#define pdMS_TO_TICKS(ms) (ms)
typedef int BaseType_t;
// The DMR glue's task and the audio task: run by the test for one round (test_task_wait ends it)
int test_task_new(void (*fn)(void *), const char *name, TaskHandle_t *task);
void test_task_wait(void);
void test_task_notify(TaskHandle_t task);
#define xTaskCreate(fn, name, stack, arg, priority, task) test_task_new(fn, name, task)
#define ulTaskNotifyTake(clear, wait) test_task_wait()
#define vTaskNotifyGiveFromISR(task, woken) ((void)(woken), test_task_notify(task))
#define xTaskNotifyGive(task) test_task_notify(task)
#define portYIELD_FROM_ISR(woken) ((void)(woken))
#define pvPortMalloc malloc
#define vPortFree free
extern int test_task_id;	// 1 the radio task
#define xTaskGetCurrentTaskHandle() ((TaskHandle_t)(long)test_task_id)
#define pcTaskGetName(task) ((void)(task), "test")
SemaphoreHandle_t test_lock_new(void);
void test_lock(SemaphoreHandle_t lock, int by);
#define xSemaphoreCreateMutex() test_lock_new()
#define xSemaphoreCreateRecursiveMutex() test_lock_new()
#define xSemaphoreTake(lock, wait) test_lock(lock, 1)
#define xSemaphoreGive(lock) test_lock(lock, -1)
#define xSemaphoreTakeRecursive(lock, wait) test_lock(lock, 1)
#define xSemaphoreGiveRecursive(lock) test_lock(lock, -1)
#endif
