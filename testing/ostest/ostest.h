/****************************************************************************
 * apps/testing/ostest/ostest.h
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

#ifndef __APPS_TESTING_OSTEST_OSTEST_H
#define __APPS_TESTING_OSTEST_OSTEST_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/percpu.h>

#ifndef PRIORITY
#  define PRIORITY 100
#endif
#include <stdbool.h>
#include <inttypes.h>
#include <signal.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The task_create task size can be specified in the defconfig file */

#ifdef CONFIG_TESTING_OSTEST_STACKSIZE
#  define STACKSIZE CONFIG_TESTING_OSTEST_STACKSIZE
#else
#  define STACKSIZE 8192
#endif

/* The number of times to execute the test can be specified in the defconfig
 * file.
 */

#ifndef CONFIG_TESTING_OSTEST_LOOPS
#  define CONFIG_TESTING_OSTEST_LOOPS 1
#endif

/* This is the number of threads that are created in the barrier test.
 * A smaller number should be selected on systems without sufficient memory
 * to start so many threads.
 */

#ifndef CONFIG_TESTING_OSTEST_NBARRIER_THREADS
#  define CONFIG_TESTING_OSTEST_NBARRIER_THREADS 8
#endif

/* If CONFIG_STDIO_LINEBUFFER is defined, the STDIO buffer will be flushed
 * on each new line.  Otherwise, STDIO needs to be explicitly flushed to
 * see the output in context.
 */

#ifndef CONFIG_STDIO_BUFFER_SIZE
#  define CONFIG_STDIO_BUFFER_SIZE 0
#endif

#if defined(CONFIG_FILE_STREAM) && CONFIG_STDIO_BUFFER_SIZE > 0 && \
    !defined(CONFIG_STDIO_LINEBUFFER)
#  define FFLUSH() fflush(stdout)
#else
#  define FFLUSH()
#endif

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/* getopt.c *****************************************************************/

int getopt_test(void);

/* libc_memmem.c ************************************************************/

int memmem_test(void);

/* libc_strto.c *************************************************************/

int strto_test(void);

/* poll_close.c *************************************************************/

int poll_close_test(void);

/* setvbuf.c ****************************************************************/

#ifndef CONFIG_STDIO_DISABLE_BUFFERING
int setvbuf_test(void);
#endif

/* dev_null.c ***************************************************************/

#ifdef CONFIG_DEV_NULL
int dev_null_test(void);
#endif

/* multiuser.c **************************************************************/

#if defined(CONFIG_TESTING_OSTEST_MULTIUSER) && defined(CONFIG_SCHED_USER_IDENTITY)
int multiuser_test(void);
#endif

/* fpu.c ********************************************************************/

void fpu_test(void);

/* aio.c ********************************************************************/

#ifdef CONFIG_TESTING_OSTEST_AIO
void aio_test(void);
#endif

/* restart.c ****************************************************************/

#ifndef CONFIG_BUILD_KERNEL
void restart_test(void);
#endif

/* waitpid.c ****************************************************************/

#ifdef CONFIG_SCHED_WAITPID
int waitpid_test(void);
#endif

/* chroot.c *****************************************************************/

#if defined(CONFIG_FS_CHROOT) && defined(CONFIG_SCHED_WAITPID) && \
    !defined(CONFIG_BUILD_KERNEL)
int chroot_test(void);
#endif

/* cwd.c ********************************************************************/

#if defined(CONFIG_FS_CWD_TRACKING) && !defined(CONFIG_DISABLE_MOUNTPOINT) && \
    !defined(CONFIG_DISABLE_PSEUDOFS_OPERATIONS)
int cwd_test(void);
#endif

/* caps.c *******************************************************************/

#if defined(CONFIG_SCHED_CAPABILITIES) && defined(CONFIG_SCHED_WAITPID) && \
    !defined(CONFIG_BUILD_KERNEL)
int caps_test(void);
#endif

/* wqueue.c *****************************************************************/

#ifdef CONFIG_TESTING_OSTEST_WQUEUE
void wqueue_test(void);
#endif

/* mutex.c ******************************************************************/

void mutex_test(void);

/* timedmutex.c *************************************************************/

void timedmutex_test(void);

/* rmutex.c *****************************************************************/

void recursive_mutex_test(void);

/* sem.c ********************************************************************/

void sem_test(void);

/* semtimed.c ***************************************************************/

void semtimed_test(void);

/* nsem.c *******************************************************************/

void nsem_test(void);

/* cond.c *******************************************************************/

void cond_test(void);

/* specific.c ***************************************************************/

void specific_test(void);

/* mqueue.c *****************************************************************/

void mqueue_test(void);

/* timedmqueue.c ************************************************************/

void timedmqueue_test(void);

/* cancel.c *****************************************************************/

void cancel_test(void);

/* robust.c *****************************************************************/

#ifndef CONFIG_PTHREAD_MUTEX_UNSAFE
void robust_test(void);
#endif

/* flockfile.c **************************************************************/

#ifdef CONFIG_FILE_STREAM
void flockfile_test(void);
#endif

/* timedwait.c **************************************************************/

void timedwait_test(void);

/* sigprocmask.c ************************************************************/

void sigprocmask_test(void);

/* pwait.c ******************************************************************/

void pwait_test(void);

/* sighelper.c **************************************************************/

bool sigset_isequal(FAR const sigset_t *left, FAR const sigset_t *right);

/* sighand.c ****************************************************************/

void sighand_test(void);

/* siginfo.c ****************************************************************/

void siginfo_test(void);

/* signest.c ****************************************************************/

void signest_test(void);

/* sigkill.c ****************************************************************/

void sigkill_test(void);

/* suspend.c ****************************************************************/

void suspend_test(void);

/* wdog.c *******************************************************************/

void wdog_test(void);

/* hrtimer.c ****************************************************************/

void hrtimer_test(void);

/* posixtimers.c ************************************************************/

void timer_test(void);
void sigev_thread_test(void);

/* roundrobin.c *************************************************************/

void rr_test(void);

/* sporadic.c ***************************************************************/

void sporadic_test(void);

/* sporadic2.c **************************************************************/

void sporadic2_test(void);

/* tls.c ********************************************************************/

void tls_test(void);

/* sched_thread_local.c *****************************************************/

void sched_thread_local_test(void);

/* pthread_rwlock.c *********************************************************/

void pthread_rwlock_test(void);

/* pthread_rwlock_cancel.c **************************************************/

void pthread_rwlock_cancel_test(void);

/* pthread_exit.c ***********************************************************/

#ifdef CONFIG_SCHED_WAITPID
void pthread_exit_test(void);
#endif

/* pthread_setstack.c *******************************************************/

void pthread_setstack_test(void);

/* pthread_cleanup.c ********************************************************/

void pthread_cleanup_test(void);

/* pthread_detached.c *******************************************************/

#ifdef CONFIG_TESTING_OSTEST_PTHREAD_DETACHED
void pthread_detached_test(void);
#endif

/* pthread_sigqueue.c *******************************************************/

#ifdef CONFIG_TESTING_OSTEST_PTHREAD_SIGQUEUE
void pthread_sigqueue_test(void);
#endif

/* barrier.c ****************************************************************/

void barrier_test(void);

/* open_cancel.c ************************************************************/

void open_cancel_test(void);

/* accept_cancel.c **********************************************************/

void accept_cancel_test(void);

/* prioinherit.c ************************************************************/

void priority_inheritance(void);

/* schedlock.c **************************************************************/

void sched_lock_test(void);

/* vfork.c ******************************************************************/

#ifdef CONFIG_ARCH_HAVE_VFORK
int vfork_test(void);
#endif

/* fork.c *******************************************************************/

#ifdef CONFIG_ARCH_HAVE_FORK
int fork_test(void);
#endif

/* setjmp.c *****************************************************************/

void setjmp_test(void);

/* cpu_call.c ***************************************************************/

#ifdef CONFIG_SMP
void cpu_call_test(void);

/* intstack.c ***************************************************************/

void intstack_test(void);

/* smp_terminate.c **********************************************************/

void smp_terminate_test(void);

/* idletask.c ***************************************************************/

void idletask_test(void);
#endif

/* spinlock.c ***************************************************************/

void spinlock_test(void);

/* task_heap.c **************************************************************/

#if defined(CONFIG_BUILD_FLAT) && defined(CONFIG_PIPES) && \
    defined(CONFIG_MM_TASK_HEAP) && CONFIG_DEV_FIFO_SIZE > 0
void task_heap_test(void);
#endif

/* cputime.c ****************************************************************/

#if defined(_POSIX_CPUTIME) && (_POSIX_CPUTIME > 0)
void cputime_test(void);
#endif

/* perf_gettime.c ***********************************************************/

#if defined(CONFIG_ARCH_HAVE_PERF_EVENTS) && defined(CONFIG_BUILD_FLAT)
void perf_gettime_test(void);
#endif

/* APIs exported (conditionally) by the OS specifically for testing of
 * priority inheritance
 */

#if defined(CONFIG_DEBUG_FEATURES) && defined(CONFIG_PRIORITY_INHERITANCE) && defined(CONFIG_SEM_PHDEBUG)
void sem_enumholders(FAR sem_t *sem);
#else
#  define sem_enumholders(sem)
#endif

/* nxevent.c ****************************************************************/

#if defined(CONFIG_SCHED_EVENTS) && defined(CONFIG_BUILD_FLAT)
void nxevent_test(void);
#endif

#endif /* __APPS_TESTING_OSTEST_OSTEST_H */
