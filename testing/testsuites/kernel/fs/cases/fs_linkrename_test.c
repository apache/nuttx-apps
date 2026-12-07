/****************************************************************************
 * apps/testing/testsuites/kernel/fs/cases/fs_linkrename_test.c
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

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <mqueue.h>
#include <semaphore.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>
#include "fstest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define LINKRENAME_MQ_NAME    "linkrename_mq"
#define LINKRENAME_MQ_PATH    CONFIG_FS_MQUEUE_VFS_PATH "/" LINKRENAME_MQ_NAME
#define LINKRENAME_SEM_NAME   "linkrename_sem"
#define LINKRENAME_SEM_PATH   CONFIG_FS_NAMED_SEMAPHORES_VFS_PATH "/" \
                              LINKRENAME_SEM_NAME
#define LINKRENAME_LINK       "/linkrename_link"
#define LINKRENAME_PATH_A     "/linkrename_a"
#define LINKRENAME_PATH_B     "/linkrename_b"
#define LINKRENAME_PATH_C     "/linkrename_c"
#define LINKRENAME_PATH_D     "/linkrename_d"
#define LINKRENAME_PATH_E     "/linkrename_e"
#define LINKRENAME_PATH_F     "/linkrename_f"
#define LINKRENAME_SLACK      256

/* mallinfo() sees the memory of a FIFO only when it comes from the user
 * heap: not in a kernel build, and not from a separate kernel heap.
 */

#if defined(CONFIG_BUILD_KERNEL) || defined(CONFIG_MM_KERNEL_HEAP) || \
    !defined(CONFIG_PIPES)
#  define LINKRENAME_NO_MALLINFO
#elif CONFIG_DEV_FIFO_SIZE <= 0
#  define LINKRENAME_NO_MALLINFO
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_fs_linkrename01
 ****************************************************************************/

#ifndef CONFIG_DISABLE_MQUEUE
void test_nuttx_fs_linkrename01(FAR void **state)
{
#  ifdef CONFIG_FS_NAMED_SEMAPHORES
  FAR sem_t *sem;
#  endif
  mqd_t mq;
  int errcode;
  int ret;

  /* mq_unlink() and sem_unlink() remove a message queue and a named
   * semaphore, so link() must not give them a second name.
   */

  mq_unlink(LINKRENAME_MQ_NAME);
  unlink(LINKRENAME_LINK);

  mq = mq_open(LINKRENAME_MQ_NAME, O_RDWR | O_CREAT, 0666, NULL);
  assert_true(mq >= 0);
  ret = link(LINKRENAME_MQ_PATH, LINKRENAME_LINK);
  errcode = errno;
  if (ret == 0)
    {
      unlink(LINKRENAME_LINK);
    }

  mq_close(mq);
  mq_unlink(LINKRENAME_MQ_NAME);
  assert_int_equal(ret, -1);
  assert_int_equal(errcode, EPERM);

#  ifdef CONFIG_FS_NAMED_SEMAPHORES
  sem_unlink(LINKRENAME_SEM_NAME);

  sem = sem_open(LINKRENAME_SEM_NAME, O_CREAT, 0666, 0);
  assert_true(sem != SEM_FAILED);
  ret = link(LINKRENAME_SEM_PATH, LINKRENAME_LINK);
  errcode = errno;
  if (ret == 0)
    {
      unlink(LINKRENAME_LINK);
    }

  sem_close(sem);
  sem_unlink(LINKRENAME_SEM_NAME);
  assert_int_equal(ret, -1);
  assert_int_equal(errcode, EPERM);
#  endif
}
#endif

/****************************************************************************
 * Name: test_nuttx_fs_linkrename02
 ****************************************************************************/

#ifdef CONFIG_PIPES
void test_nuttx_fs_linkrename02(FAR void **state)
{
#  ifndef LINKRENAME_NO_MALLINFO
  struct mallinfo before;
  struct mallinfo mid;
  struct mallinfo after;
#  endif
  struct stat buf1;
  struct stat buf2;

  /* rename() of a hard link, and of a node that a hard link names, keeps
   * one node for all names.  The buffer of the FIFO goes with its last
   * name.
   */

  unlink(LINKRENAME_PATH_A);
  unlink(LINKRENAME_PATH_B);
  unlink(LINKRENAME_PATH_C);
  unlink(LINKRENAME_PATH_D);
#  ifndef LINKRENAME_NO_MALLINFO
  get_mem_info(&before);
#  endif

  assert_int_equal(mkfifo(LINKRENAME_PATH_A, 0666), 0);
  assert_int_equal(link(LINKRENAME_PATH_A, LINKRENAME_PATH_B), 0);
  assert_int_equal(rename(LINKRENAME_PATH_B, LINKRENAME_PATH_C), 0);
  assert_int_equal(stat(LINKRENAME_PATH_A, &buf1), 0);
  assert_int_equal(stat(LINKRENAME_PATH_C, &buf2), 0);
  assert_int_equal(buf1.st_nlink, 2);
  assert_int_equal(buf2.st_nlink, 2);

  assert_int_equal(rename(LINKRENAME_PATH_A, LINKRENAME_PATH_D), 0);
  assert_int_equal(stat(LINKRENAME_PATH_C, &buf1), 0);
  assert_int_equal(stat(LINKRENAME_PATH_D, &buf2), 0);
  assert_int_equal(buf1.st_ino, buf2.st_ino);
  assert_int_equal(buf1.st_nlink, 2);
  assert_int_equal(buf2.st_nlink, 2);

  assert_int_equal(unlink(LINKRENAME_PATH_C), 0);
#  ifndef LINKRENAME_NO_MALLINFO
  get_mem_info(&mid);
#  endif
  assert_int_equal(unlink(LINKRENAME_PATH_D), 0);
#  ifndef LINKRENAME_NO_MALLINFO
  get_mem_info(&after);

  assert_true(mid.uordblks >= before.uordblks + CONFIG_DEV_FIFO_SIZE);
  assert_true(after.uordblks <= before.uordblks + LINKRENAME_SLACK);
#  endif
}

/****************************************************************************
 * Name: test_nuttx_fs_linkrename03
 ****************************************************************************/

void test_nuttx_fs_linkrename03(FAR void **state)
{
#  ifdef LINKRENAME_NO_MALLINFO
  skip();
#  else
  struct mallinfo before;
  struct mallinfo after;

  /* rename() over the last name of a FIFO frees the replaced FIFO */

  unlink(LINKRENAME_PATH_E);
  unlink(LINKRENAME_PATH_F);
  get_mem_info(&before);

  assert_int_equal(mkfifo(LINKRENAME_PATH_E, 0666), 0);
  assert_int_equal(mkfifo(LINKRENAME_PATH_F, 0666), 0);
  assert_int_equal(rename(LINKRENAME_PATH_E, LINKRENAME_PATH_F), 0);
  assert_int_equal(unlink(LINKRENAME_PATH_F), 0);
  get_mem_info(&after);

  assert_true(after.uordblks <= before.uordblks + LINKRENAME_SLACK);
#  endif
}
#endif
