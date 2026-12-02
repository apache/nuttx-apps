/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/bluedroid_freertos.c
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed to the Apache Software Foundation (ASF) under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.  The
 * ASF licenses this file to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance with the
 * License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
 * License for the specific language governing permissions and limitations
 * under the License.
 *
 ****************************************************************************/

/* The FreeRTOS tasks, semaphores and queues that Bluedroid uses (through
 * its osi layer, and in a few places directly), on POSIX threads.  Ticks
 * are milliseconds.  Waits with a timeout use CLOCK_MONOTONIC.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <time.h>
#include <sys/param.h>

#include <nuttx/clock.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct bluedroid_task_s
{
  FAR struct bluedroid_task_s *flink;   /* Next in g_tasks */
  pthread_t thread;
  TaskFunction_t entry;
  FAR void *arg;
  eTaskState state;                     /* eRunning or eSuspended */
  bool deleted;                         /* Deleted while suspended */
  char name[configMAX_TASK_NAME_LEN];
};

struct bluedroid_sem_s
{
  pthread_mutex_t lock;
  pthread_cond_t cond;
  int type;                             /* BLUEDROID_SEM_* */
  unsigned int count;                   /* Free units (not recursive) */
  unsigned int max;
  pthread_t owner;                      /* Recursive mutex: holder */
  unsigned int depth;                   /* Recursive mutex: holds */
};

struct bluedroid_queue_s
{
  pthread_mutex_t lock;
  pthread_cond_t notempty;
  pthread_cond_t notfull;
  size_t itemsize;
  unsigned int length;                  /* Capacity in items */
  unsigned int count;                   /* Items queued */
  unsigned int head;                    /* Index of the oldest item */
  uint8_t data[1];                      /* length * itemsize bytes */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* The tasks created here, so that a thread finds its own handle, and the
 * condition on which a task's state changes are waited for.
 */

static pthread_mutex_t g_task_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_task_cond = PTHREAD_COND_INITIALIZER;
static FAR struct bluedroid_task_s *g_tasks;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int cond_init(FAR pthread_cond_t *cond)
{
  pthread_condattr_t attr;
  int ret;

  pthread_condattr_init(&attr);
  pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
  ret = pthread_cond_init(cond, &attr);
  pthread_condattr_destroy(&attr);
  return ret;
}

static void ticks2time(FAR struct timespec *ts, TickType_t ticks)
{
  ts->tv_sec  = ticks / MSEC_PER_SEC;
  ts->tv_nsec = ticks % MSEC_PER_SEC * NSEC_PER_MSEC;
}

static void deadline(FAR struct timespec *ts, TickType_t ticks)
{
  struct timespec delay;

  clock_gettime(CLOCK_MONOTONIC, ts);
  ticks2time(&delay, ticks);
  clock_timespec_add(ts, &delay, ts);
}

/* Wait on cond, with lock held, for at most the time left until abstime
 * (forever if ticks is portMAX_DELAY).  Returns 0 or ETIMEDOUT.
 */

static int cond_wait(FAR pthread_cond_t *cond, FAR pthread_mutex_t *lock,
                     TickType_t ticks, FAR const struct timespec *abstime)
{
  if (ticks == 0)
    {
      return ETIMEDOUT;
    }

  if (ticks == portMAX_DELAY)
    {
      return pthread_cond_wait(cond, lock);
    }

  return pthread_cond_timedwait(cond, lock, abstime);
}

static FAR struct bluedroid_task_s *task_find(pthread_t thread)
{
  FAR struct bluedroid_task_s *task;

  for (task = g_tasks; task != NULL; task = task->flink)
    {
      if (pthread_equal(task->thread, thread))
        {
          break;
        }
    }

  return task;
}

static void task_remove(FAR struct bluedroid_task_s *task)
{
  FAR struct bluedroid_task_s **pp;

  for (pp = &g_tasks; *pp != NULL; pp = &(*pp)->flink)
    {
      if (*pp == task)
        {
          *pp = task->flink;
          break;
        }
    }
}

/* FreeRTOS priorities count up from 0 to configMAX_PRIORITIES - 1; the
 * stack's tasks sit just below the top.  The top maps onto one below
 * CONFIG_BLUEDROID_PRIORITY, the priority of the HCI reader.
 */

static int task_priority(UBaseType_t priority)
{
  int prio = CONFIG_BLUEDROID_PRIORITY - configMAX_PRIORITIES + priority;
  int min = sched_get_priority_min(SCHED_FIFO);
  int max = sched_get_priority_max(SCHED_FIFO);

  return MIN(MAX(prio, min), max);
}

static FAR void *task_main(FAR void *arg)
{
  FAR struct bluedroid_task_s *task = arg;

  /* Wait until bluedroid_task_create() is done with the task */

  pthread_mutex_lock(&g_task_lock);
  pthread_mutex_unlock(&g_task_lock);

  task->entry(task->arg);

  /* A FreeRTOS task must not return; one that does is deleted. */

  bluedroid_task_delete(NULL);
  return NULL;
}

static bool sem_available(FAR struct bluedroid_sem_s *sem)
{
  if (sem->type == BLUEDROID_SEM_RECURSIVE)
    {
      return sem->depth == 0 || pthread_equal(sem->owner, pthread_self());
    }

  return sem->count > 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/* Tasks */

BaseType_t bluedroid_task_create(TaskFunction_t entry, FAR const char *name,
                                 uint32_t stack_size, FAR void *arg,
                                 UBaseType_t priority,
                                 FAR TaskHandle_t *handle, BaseType_t core)
{
  FAR struct bluedroid_task_s *task;
  struct sched_param param;
  pthread_attr_t attr;
  size_t stack;
  int ret;

  UNUSED(core);

  task = calloc(1, sizeof(*task));
  if (task == NULL)
    {
      return pdFAIL;
    }

  strlcpy(task->name, name != NULL ? name : "bluedroid",
          sizeof(task->name));
  task->entry = entry;
  task->arg   = arg;
  task->state = eRunning;

  /* ESP-IDF's sizes are in bytes, for a 32-bit target */

  stack = stack_size * sizeof(FAR void *) / 4;
  if (stack < CONFIG_BLUEDROID_STACKSIZE_MIN)
    {
      stack = CONFIG_BLUEDROID_STACKSIZE_MIN;
    }

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, stack);
  pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  param.sched_priority = task_priority(priority);
  pthread_attr_setschedparam(&attr, &param);

  pthread_mutex_lock(&g_task_lock);
  task->flink = g_tasks;
  g_tasks     = task;
  ret = pthread_create(&task->thread, &attr, task_main, task);
  if (ret == 0)
    {
      /* The task waits for the lock before it runs: it cannot have
       * returned and freed itself yet.
       */

      pthread_setname_np(task->thread, task->name);
    }
  else
    {
      task_remove(task);
    }

  pthread_mutex_unlock(&g_task_lock);
  pthread_attr_destroy(&attr);

  if (ret != 0)
    {
      syslog(LOG_ERR, "bluedroid: cannot create task %s: %d\n",
             task->name, ret);
      free(task);
      return pdFAIL;
    }

  if (handle != NULL)
    {
      *handle = task;
    }

  return pdPASS;
}

TaskHandle_t bluedroid_task_create_static(TaskFunction_t entry,
                                          FAR const char *name,
                                          uint32_t stack_size,
                                          FAR void *arg,
                                          UBaseType_t priority,
                                          FAR StackType_t *stack,
                                          FAR StaticTask_t *tcb,
                                          BaseType_t core)
{
  TaskHandle_t task = NULL;

  /* The thread library provides the stack and the control block. */

  UNUSED(stack);
  UNUSED(tcb);

  bluedroid_task_create(entry, name, stack_size, arg, priority, &task,
                        core);
  return task;
}

/* Deleting another task is supported when it has suspended itself, which
 * is how the stack stops its threads (osi_thread_free()): it then leaves
 * and is joined.  A running task can only be cancelled.
 */

void bluedroid_task_delete(TaskHandle_t task)
{
  FAR struct bluedroid_task_s *self;
  bool suspended;

  pthread_mutex_lock(&g_task_lock);
  self = task_find(pthread_self());
  if (task == NULL || task == self)
    {
      if (self != NULL)
        {
          task_remove(self);
          free(self);
        }

      pthread_mutex_unlock(&g_task_lock);
      pthread_detach(pthread_self());
      pthread_exit(NULL);
    }

  suspended = task->state == eSuspended;
  task->deleted = true;
  pthread_cond_broadcast(&g_task_cond);
  pthread_mutex_unlock(&g_task_lock);

  if (!suspended)
    {
      pthread_cancel(task->thread);
    }

  pthread_join(task->thread, NULL);

  pthread_mutex_lock(&g_task_lock);
  task_remove(task);
  pthread_mutex_unlock(&g_task_lock);
  free(task);
}

/* Only a task suspending itself is supported; it stays suspended until it
 * is deleted (there is no resume), and then leaves.
 */

void bluedroid_task_suspend(TaskHandle_t task)
{
  FAR struct bluedroid_task_s *self;

  pthread_mutex_lock(&g_task_lock);
  self = task_find(pthread_self());
  if (self == NULL || (task != NULL && task != self))
    {
      pthread_mutex_unlock(&g_task_lock);
      syslog(LOG_ERR, "bluedroid: only a task may suspend itself\n");
      return;
    }

  self->state = eSuspended;
  pthread_cond_broadcast(&g_task_cond);
  while (!self->deleted)
    {
      pthread_cond_wait(&g_task_cond, &g_task_lock);
    }

  pthread_mutex_unlock(&g_task_lock);
  pthread_exit(NULL);
}

void bluedroid_task_delay(TickType_t ticks)
{
  struct timespec ts;

  if (ticks == 0)
    {
      sched_yield();
      return;
    }

  ticks2time(&ts, ticks);
  while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
    {
    }
}

void bluedroid_task_set_priority(TaskHandle_t task, UBaseType_t priority)
{
  pthread_setschedprio(task != NULL ? task->thread : pthread_self(),
                       task_priority(priority));
}

FAR char *bluedroid_task_get_name(TaskHandle_t task)
{
  if (task == NULL)
    {
      task = bluedroid_task_self();
    }

  return task != NULL ? task->name : "";
}

eTaskState bluedroid_task_get_state(TaskHandle_t task)
{
  eTaskState state;

  pthread_mutex_lock(&g_task_lock);
  state = task->state;
  pthread_mutex_unlock(&g_task_lock);
  return state;
}

TaskHandle_t bluedroid_task_self(void)
{
  FAR struct bluedroid_task_s *task;

  pthread_mutex_lock(&g_task_lock);
  task = task_find(pthread_self());
  pthread_mutex_unlock(&g_task_lock);
  return task;
}

/* Semaphores and mutexes */

SemaphoreHandle_t bluedroid_sem_create(int type, UBaseType_t max,
                                       UBaseType_t initial)
{
  FAR struct bluedroid_sem_s *sem;

  sem = calloc(1, sizeof(*sem));
  if (sem == NULL)
    {
      return NULL;
    }

  pthread_mutex_init(&sem->lock, NULL);
  if (cond_init(&sem->cond) != 0)
    {
      pthread_mutex_destroy(&sem->lock);
      free(sem);
      return NULL;
    }

  sem->type  = type;
  sem->max   = max;
  sem->count = initial;
  return sem;
}

BaseType_t bluedroid_sem_take(SemaphoreHandle_t sem, TickType_t ticks)
{
  struct timespec abstime;
  BaseType_t taken = pdFALSE;
  int ret = 0;

  if (sem == NULL)
    {
      return pdFALSE;
    }

  if (ticks != portMAX_DELAY)
    {
      deadline(&abstime, ticks);
    }

  pthread_mutex_lock(&sem->lock);
  for (; ; )
    {
      if (sem_available(sem))
        {
          if (sem->type == BLUEDROID_SEM_RECURSIVE)
            {
              sem->owner = pthread_self();
              sem->depth++;
            }
          else
            {
              sem->count--;
            }

          taken = pdTRUE;
          break;
        }

      if (ret == ETIMEDOUT)
        {
          break;
        }

      ret = cond_wait(&sem->cond, &sem->lock, ticks, &abstime);
    }

  pthread_mutex_unlock(&sem->lock);
  return taken;
}

BaseType_t bluedroid_sem_give(SemaphoreHandle_t sem)
{
  BaseType_t given = pdFALSE;

  if (sem == NULL)
    {
      return pdFALSE;
    }

  pthread_mutex_lock(&sem->lock);
  if (sem->type == BLUEDROID_SEM_RECURSIVE)
    {
      if (sem->depth > 0 && pthread_equal(sem->owner, pthread_self()))
        {
          given = pdTRUE;
          if (--sem->depth == 0)
            {
              pthread_cond_signal(&sem->cond);
            }
        }
    }
  else if (sem->count < sem->max)
    {
      sem->count++;
      given = pdTRUE;
      pthread_cond_signal(&sem->cond);
    }

  pthread_mutex_unlock(&sem->lock);
  return given;
}

void bluedroid_sem_delete(SemaphoreHandle_t sem)
{
  if (sem != NULL)
    {
      pthread_cond_destroy(&sem->cond);
      pthread_mutex_destroy(&sem->lock);
      free(sem);
    }
}

/* Queues of fixed-size items, copied in and out */

QueueHandle_t bluedroid_queue_create(UBaseType_t length,
                                     UBaseType_t item_size)
{
  FAR struct bluedroid_queue_s *queue;

  if (length == 0 || item_size == 0)
    {
      return NULL;
    }

  /* In size_t: on a 64-bit target an unsigned int product could wrap */

  queue = calloc(1, sizeof(*queue) + (size_t)length * item_size);
  if (queue == NULL)
    {
      return NULL;
    }

  pthread_mutex_init(&queue->lock, NULL);
  if (cond_init(&queue->notempty) != 0)
    {
      goto errout_with_lock;
    }

  if (cond_init(&queue->notfull) != 0)
    {
      goto errout_with_notempty;
    }

  queue->itemsize = item_size;
  queue->length   = length;
  return queue;

errout_with_notempty:
  pthread_cond_destroy(&queue->notempty);

errout_with_lock:
  pthread_mutex_destroy(&queue->lock);
  free(queue);
  return NULL;
}

BaseType_t bluedroid_queue_send(QueueHandle_t queue, FAR const void *item,
                                TickType_t ticks)
{
  struct timespec abstime;
  BaseType_t sent = pdFALSE;
  int ret = 0;

  if (ticks != portMAX_DELAY)
    {
      deadline(&abstime, ticks);
    }

  pthread_mutex_lock(&queue->lock);
  for (; ; )
    {
      if (queue->count < queue->length)
        {
          unsigned int tail = (queue->head + queue->count) % queue->length;

          memcpy(&queue->data[tail * queue->itemsize], item,
                 queue->itemsize);
          queue->count++;
          pthread_cond_signal(&queue->notempty);
          sent = pdTRUE;
          break;
        }

      if (ret == ETIMEDOUT)
        {
          break;
        }

      ret = cond_wait(&queue->notfull, &queue->lock, ticks, &abstime);
    }

  pthread_mutex_unlock(&queue->lock);
  return sent;
}

BaseType_t bluedroid_queue_receive(QueueHandle_t queue, FAR void *item,
                                   TickType_t ticks)
{
  struct timespec abstime;
  BaseType_t received = pdFALSE;
  int ret = 0;

  if (ticks != portMAX_DELAY)
    {
      deadline(&abstime, ticks);
    }

  pthread_mutex_lock(&queue->lock);
  for (; ; )
    {
      if (queue->count > 0)
        {
          memcpy(item, &queue->data[queue->head * queue->itemsize],
                 queue->itemsize);
          queue->head = (queue->head + 1) % queue->length;
          queue->count--;
          pthread_cond_signal(&queue->notfull);
          received = pdTRUE;
          break;
        }

      if (ret == ETIMEDOUT)
        {
          break;
        }

      ret = cond_wait(&queue->notempty, &queue->lock, ticks, &abstime);
    }

  pthread_mutex_unlock(&queue->lock);
  return received;
}

void bluedroid_queue_delete(QueueHandle_t queue)
{
  if (queue != NULL)
    {
      pthread_cond_destroy(&queue->notfull);
      pthread_cond_destroy(&queue->notempty);
      pthread_mutex_destroy(&queue->lock);
      free(queue);
    }
}

UBaseType_t bluedroid_queue_spaces(QueueHandle_t queue)
{
  UBaseType_t spaces;

  pthread_mutex_lock(&queue->lock);
  spaces = queue->length - queue->count;
  pthread_mutex_unlock(&queue->lock);
  return spaces;
}

UBaseType_t bluedroid_queue_waiting(QueueHandle_t queue)
{
  UBaseType_t waiting;

  pthread_mutex_lock(&queue->lock);
  waiting = queue->count;
  pthread_mutex_unlock(&queue->lock);
  return waiting;
}
