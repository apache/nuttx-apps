############################################################################
# apps/testing/ostest/Makefile
#
# SPDX-License-Identifier: Apache-2.0
#
# Licensed to the Apache Software Foundation (ASF) under one or more
# contributor license agreements.  See the NOTICE file distributed with
# this work for additional information regarding copyright ownership.  The
# ASF licenses this file to you under the Apache License, Version 2.0 (the
# "License"); you may not use this file except in compliance with the
# License.  You may obtain a copy of the License at
#
#   http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
# License for the specific language governing permissions and limitations
# under the License.
#
############################################################################

include $(APPDIR)/Make.defs

# ostest built-in application info

PROGNAME = ostest
PRIORITY = SCHED_PRIORITY_DEFAULT
STACKSIZE = $(CONFIG_DEFAULT_TASK_STACKSIZE)
MODULE = $(CONFIG_TESTING_OSTEST)

# NuttX OS Test

CSRCS  = getopt.c libc_memmem.c libc_strto.c restart.c sighelper.c

ifeq ($(CONFIG_TESTING_OSTEST_POLL_CLOSE),y)
CSRCS += poll_close.c
endif

ifeq ($(CONFIG_ENABLE_ALL_SIGNALS),y)
CSRCS += sighand.c siginfo.c signest.c
endif

ifneq ($(CONFIG_DISABLE_ALL_SIGNALS),y)
CSRCS += sigprocmask.c
endif

MAINSRC = ostest_main.c

ifeq ($(CONFIG_DEV_NULL),y)
CSRCS += dev_null.c
endif

ifeq ($(CONFIG_SIG_SIGSTOP_ACTION),y)
ifeq ($(CONFIG_SIG_SIGKILL_ACTION),y)
CSRCS += suspend.c
endif
endif

ifeq ($(CONFIG_SIG_SIGKILL_ACTION),y)
CSRCS += sigkill.c
endif

ifeq ($(CONFIG_ARCH_FPU),y)
ifneq ($(CONFIG_TESTING_OSTEST_FPUTESTDISABLE),y)
CSRCS += fpu.c
endif
endif

ifeq ($(CONFIG_FS_CWD_TRACKING),y)
ifneq ($(CONFIG_DISABLE_MOUNTPOINT),y)
ifneq ($(CONFIG_DISABLE_PSEUDOFS_OPERATIONS),y)
CSRCS += cwd.c
endif
endif
endif

ifneq ($(CONFIG_STDIO_DISABLE_BUFFERING),y)
CSRCS += setvbuf.c
endif

ifneq ($(CONFIG_TLS_NELEM),0)
CSRCS += tls.c
endif

ifeq ($(CONFIG_SCHED_THREAD_LOCAL),y)
CSRCS += sched_thread_local.c
endif

ifeq ($(CONFIG_TESTING_OSTEST_AIO),y)
CSRCS += aio.c
endif

ifeq ($(CONFIG_TESTING_OSTEST_MULTIUSER),y)
CSRCS += multiuser.c
endif

ifeq ($(CONFIG_SCHED_WAITPID),y)
CSRCS += waitpid.c
ifeq ($(CONFIG_SCHED_CAPABILITIES),y)
ifneq ($(CONFIG_BUILD_KERNEL),y)
CSRCS += caps.c
endif
endif
endif

ifeq ($(CONFIG_FS_CHROOT),y)
ifeq ($(CONFIG_SCHED_WAITPID),y)
ifneq ($(CONFIG_BUILD_KERNEL),y)
CSRCS += chroot.c
endif
endif
endif

ifneq ($(CONFIG_DISABLE_PTHREAD),y)
CSRCS += cancel.c cond.c mutex.c timedmutex.c sem.c semtimed.c barrier.c
CSRCS += open_cancel.c
CSRCS += accept_cancel.c
CSRCS += timedwait.c pthread_rwlock.c pthread_rwlock_cancel.c schedlock.c
CSRCS += pthread_setstack.c
ifeq ($(CONFIG_TESTING_OSTEST_PTHREAD_DETACHED),y)
CSRCS += pthread_detached.c
endif

ifeq ($(CONFIG_TESTING_OSTEST_PTHREAD_SIGQUEUE),y)
CSRCS += pthread_sigqueue.c
endif

ifeq ($(CONFIG_ENABLE_ALL_SIGNALS),y)
CSRCS += pwait.c
endif

ifeq ($(CONFIG_SCHED_WAITPID),y)
CSRCS += pthread_exit.c
endif

ifneq ($(CONFIG_TLS_NELEM),0)
CSRCS += specific.c
endif

ifneq ($(CONFIG_TLS_NCLEANUP),0)
CSRCS += pthread_cleanup.c
endif

ifneq ($(CONFIG_PTHREAD_MUTEX_UNSAFE),y)
CSRCS += robust.c
endif

ifeq ($(CONFIG_FILE_STREAM),y)
CSRCS += flockfile.c
endif

ifeq ($(CONFIG_PTHREAD_MUTEX_TYPES),y)
CSRCS += rmutex.c
endif

ifeq ($(CONFIG_FS_NAMED_SEMAPHORES),y)
CSRCS += nsem.c
endif

ifneq ($(CONFIG_RR_INTERVAL),0)
CSRCS += roundrobin.c
endif

ifeq ($(CONFIG_SCHED_SPORADIC),y)
CSRCS += sporadic.c sporadic2.c
endif

ifeq ($(CONFIG_PRIORITY_INHERITANCE),y)
CSRCS += prioinherit.c
endif
endif # CONFIG_DISABLE_PTHREAD

ifeq ($(CONFIG_TESTING_OSTEST_WQUEUE),y)
CSRCS += wqueue.c
endif

ifneq ($(CONFIG_DISABLE_MQUEUE),y)
ifneq ($(CONFIG_DISABLE_PTHREAD),y)
CSRCS += timedmqueue.c
ifneq ($(CONFIG_DISABLE_ALL_SIGNALS),y)
CSRCS += mqueue.c
endif
endif # CONFIG_DISABLE_PTHREAD
endif # CONFIG_DISABLE_MQUEUE

ifneq ($(CONFIG_DISABLE_POSIX_TIMERS),y)
CSRCS += posixtimer.c
ifeq ($(CONFIG_SIG_EVTHREAD),y)
CSRCS += sigev_thread.c
endif
endif

# Each test is built where the primitive it tests exists.

ifeq ($(CONFIG_ARCH_HAVE_VFORK),y)
CSRCS += vfork.c
endif

ifeq ($(CONFIG_ARCH_HAVE_FORK),y)
CSRCS += fork.c
endif

ifeq ($(CONFIG_ARCH_SETJMP_H),y)
CSRCS += setjmp.c
endif

ifeq ($(CONFIG_SMP),y)
CSRCS += cpu_call.c
CSRCS += intstack.c
CSRCS += smp_terminate.c
CSRCS += idletask.c
endif

ifeq ($(CONFIG_SCHED_EVENTS),y)
ifeq ($(CONFIG_BUILD_FLAT),y)
CSRCS += nxevent.c
endif
endif

# perf_gettime() and perf_getfreq() live in the kernel and are not system
# calls, so only a flat build can reach them from here.

ifeq ($(CONFIG_ARCH_HAVE_PERF_EVENTS),y)
ifeq ($(CONFIG_BUILD_FLAT),y)
CSRCS += perf_gettime.c
endif
endif

# The CPU-time clocks only exist when the kernel advertises
# _POSIX_CPUTIME, which follows CONFIG_SCHED_CRITMONITOR_MAXTIME_THREAD.

ifneq ($(CONFIG_SCHED_CRITMONITOR_MAXTIME_THREAD),)
ifneq ($(CONFIG_SCHED_CRITMONITOR_MAXTIME_THREAD),-1)
CSRCS += cputime.c
endif
endif

ifeq ($(CONFIG_BUILD_FLAT),y)
CSRCS += wdog.c spinlock.c hrtimer.c
endif

# The test sees the memory of the kernel, which works only in a flat build

ifeq ($(CONFIG_BUILD_FLAT)$(CONFIG_MM_TASK_HEAP)$(CONFIG_PIPES),yyy)
ifneq ($(CONFIG_DEV_FIFO_SIZE),0)
CSRCS += task_heap.c
endif
endif

include $(APPDIR)/Application.mk
