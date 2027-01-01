# ##############################################################################
# apps/testing/ostest/CMakeLists.txt
#
# SPDX-License-Identifier: Apache-2.0
#
# Licensed to the Apache Software Foundation (ASF) under one or more contributor
# license agreements.  See the NOTICE file distributed with this work for
# additional information regarding copyright ownership.  The ASF licenses this
# file to you under the Apache License, Version 2.0 (the "License"); you may not
# use this file except in compliance with the License.  You may obtain a copy of
# the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
# License for the specific language governing permissions and limitations under
# the License.
#
# ##############################################################################

if(CONFIG_TESTING_OSTEST)

  set(SRCS getopt.c libc_memmem.c libc_strto.c restart.c sighelper.c)

  if(CONFIG_TESTING_OSTEST_POLL_CLOSE)
    list(APPEND SRCS poll_close.c)
  endif()

  if(CONFIG_ENABLE_ALL_SIGNALS)
    list(APPEND SRCS sighand.c siginfo.c signest.c)
  endif()

  if(NOT CONFIG_DISABLE_ALL_SIGNALS)
    list(APPEND SRCS sigprocmask.c)
  endif()

  if(CONFIG_DEV_NULL)
    list(APPEND SRCS dev_null.c)
  endif()

  if(CONFIG_SIG_SIGSTOP_ACTION)
    if(CONFIG_SIG_SIGKILL_ACTION)
      list(APPEND SRCS suspend.c)
    endif()
  endif()

  if(CONFIG_SIG_SIGKILL_ACTION)
    list(APPEND SRCS sigkill.c)
  endif()

  if(CONFIG_ARCH_FPU)
    if(NOT CONFIG_TESTING_OSTEST_FPUTESTDISABLE)
      list(APPEND SRCS fpu.c)
    endif()
  endif()

  if(CONFIG_FS_CWD_TRACKING
     AND NOT CONFIG_DISABLE_MOUNTPOINT
     AND NOT CONFIG_DISABLE_PSEUDOFS_OPERATIONS)
    list(APPEND SRCS cwd.c)
  endif()

  if(NOT CONFIG_STDIO_DISABLE_BUFFERING)
    list(APPEND SRCS setvbuf.c)
  endif()

  if(NOT CONFIG_TLS_NELEM EQUAL 0)
    list(APPEND SRCS tls.c)
  endif()

  if(CONFIG_TESTING_OSTEST_AIO)
    list(APPEND SRCS aio.c)
  endif()

  if(CONFIG_TESTING_OSTEST_MULTIUSER)
    list(APPEND SRCS multiuser.c)
  endif()

  if(CONFIG_SCHED_WAITPID)
    list(APPEND SRCS waitpid.c)
    if(CONFIG_SCHED_CAPABILITIES AND NOT CONFIG_BUILD_KERNEL)
      list(APPEND SRCS caps.c)
    endif()
  endif()

  if(CONFIG_FS_CHROOT)
    if(CONFIG_SCHED_WAITPID)
      if(NOT CONFIG_BUILD_KERNEL)
        list(APPEND SRCS chroot.c)
      endif()
    endif()
  endif()

  if(NOT CONFIG_DISABLE_PTHREAD)
    list(
      APPEND
      SRCS
      cancel.c
      cond.c
      mutex.c
      timedmutex.c
      sem.c
      semtimed.c
      barrier.c
      open_cancel.c
      accept_cancel.c)
    list(APPEND SRCS timedwait.c pthread_rwlock.c pthread_rwlock_cancel.c
         schedlock.c)
    list(APPEND SRCS pthread_setstack.c)

    if(CONFIG_TESTING_OSTEST_PTHREAD_DETACHED)
      list(APPEND SRCS pthread_detached.c)
    endif()

    if(CONFIG_TESTING_OSTEST_PTHREAD_SIGQUEUE)
      list(APPEND SRCS pthread_sigqueue.c)
    endif()

    if(CONFIG_ENABLE_ALL_SIGNALS)
      list(APPEND SRCS pwait.c)
    endif()

    if(CONFIG_SCHED_WAITPID)
      list(APPEND SRCS pthread_exit.c)
    endif()

    if(NOT CONFIG_TLS_NELEM EQUAL 0)
      list(APPEND SRCS specific.c)
    endif()

    if(CONFIG_SCHED_THREAD_LOCAL)
      list(APPEND SRCS sched_thread_local.c)
    endif()

    if(NOT CONFIG_TLS_NCLEANUP EQUAL 0)
      list(APPEND SRCS pthread_cleanup.c)
    endif()

    if(NOT CONFIG_PTHREAD_MUTEX_UNSAFE)
      list(APPEND SRCS robust.c)
    endif()

    if(CONFIG_FILE_STREAM)
      list(APPEND SRCS flockfile.c)
    endif()

    if(CONFIG_PTHREAD_MUTEX_TYPES)
      list(APPEND SRCS rmutex.c)
    endif()

    if(CONFIG_FS_NAMED_SEMAPHORES)
      list(APPEND SRCS nsem.c)
    endif()

    if(NOT "${CONFIG_RR_INTERVAL}" STREQUAL "0")
      list(APPEND SRCS roundrobin.c)
    endif()

    if(CONFIG_SCHED_SPORADIC)
      list(APPEND SRCS sporadic.c sporadic2.c)
    endif()

    if(CONFIG_PRIORITY_INHERITANCE)
      list(APPEND SRCS prioinherit.c)
    endif() # CONFIG_PRIORITY_INHERITANCE
  endif() # CONFIG_DISABLE_PTHREAD

  if(CONFIG_TESTING_OSTEST_WQUEUE)
    list(APPEND SRCS wqueue.c)
  endif()

  if(NOT CONFIG_DISABLE_MQUEUE)
    if(NOT CONFIG_DISABLE_PTHREAD)
      list(APPEND SRCS timedmqueue.c)
      if(NOT CONFIG_DISABLE_ALL_SIGNALS)
        list(APPEND SRCS mqueue.c)
      endif()
    endif() # CONFIG_DISABLE_PTHREAD
  endif() # CONFIG_DISABLE_MQUEUE

  if(NOT CONFIG_DISABLE_POSIX_TIMERS)
    list(APPEND SRCS posixtimer.c)
    if(CONFIG_SIG_EVTHREAD)
      list(APPEND SRCS sigev_thread.c)
    endif()
  endif()

  if(CONFIG_ARCH_HAVE_VFORK)
    list(APPEND SRCS vfork.c)
  endif()

  if(CONFIG_ARCH_HAVE_FORK)
    list(APPEND SRCS fork.c)
  endif()

  if(CONFIG_ARCH_SETJMP_H)
    list(APPEND SRCS setjmp.c)
  endif()

  if(CONFIG_SMP)
    list(APPEND SRCS cpu_call.c intstack.c smp_terminate.c idletask.c)
  endif()

  if(CONFIG_SCHED_EVENTS AND CONFIG_BUILD_FLAT)
    list(APPEND SRCS nxevent.c)
  endif()

  # perf_gettime() and perf_getfreq() live in the kernel and are not system
  # calls, so only a flat build can reach them from here.

  if(CONFIG_ARCH_HAVE_PERF_EVENTS AND CONFIG_BUILD_FLAT)
    list(APPEND SRCS perf_gettime.c)
  endif()

  # The CPU-time clocks only exist when the kernel advertises _POSIX_CPUTIME,
  # which follows CONFIG_SCHED_CRITMONITOR_MAXTIME_THREAD.

  if(CONFIG_SCHED_CRITMONITOR_MAXTIME_THREAD GREATER_EQUAL 0)
    list(APPEND SRCS cputime.c)
  endif()

  if(CONFIG_BUILD_FLAT)
    list(APPEND SRCS wdog.c spinlock.c hrtimer.c)
  endif()

  # The test sees the memory of the kernel, which works only in a flat build

  if(CONFIG_BUILD_FLAT
     AND CONFIG_MM_TASK_HEAP
     AND CONFIG_PIPES
     AND NOT CONFIG_DEV_FIFO_SIZE EQUAL 0)
    list(APPEND SRCS task_heap.c)
  endif()

  set(OSTEST_SRCS ostest_main.c ${SRCS})
  nuttx_add_application(NAME ostest SRCS ${OSTEST_SRCS} STACKSIZE
                        ${CONFIG_DEFAULT_TASK_STACKSIZE})

endif()
