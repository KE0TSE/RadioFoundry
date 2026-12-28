// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Just enough of the RTOS for the host test of the full image's board files. The test counts the locks.
#ifndef HD2_TEST_RTOS_H
#define HD2_TEST_RTOS_H
#include <stdint.h>
typedef void *SemaphoreHandle_t;
typedef void *TaskHandle_t;
#define portMAX_DELAY 0xffffffffu
#define taskSCHEDULER_RUNNING 2
#define xTaskGetSchedulerState() taskSCHEDULER_RUNNING
#define xTaskGetCurrentTaskHandle() ((TaskHandle_t)1)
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
