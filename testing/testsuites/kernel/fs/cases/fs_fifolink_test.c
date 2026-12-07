/****************************************************************************
 * apps/testing/testsuites/kernel/fs/cases/fs_fifolink_test.c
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
#include <malloc.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>
#include "fstest.h"

#ifdef CONFIG_PIPES

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define FIFOLINK_PATH_A  "/fifolink_a"
#define FIFOLINK_PATH_B  "/fifolink_b"
#define FIFOLINK_SLACK   256

/* mallinfo() sees the memory of a FIFO only when it comes from the user
 * heap: not in a kernel build, and not from a separate kernel heap.
 */

#if defined(CONFIG_BUILD_KERNEL) || defined(CONFIG_MM_KERNEL_HEAP) || \
    CONFIG_DEV_FIFO_SIZE <= 0
#  define FIFOLINK_NO_MALLINFO
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_fs_fifolink01
 ****************************************************************************/

void test_nuttx_fs_fifolink01(FAR void **state)
{
#ifndef FIFOLINK_NO_MALLINFO
  struct mallinfo before;
  struct mallinfo mid;
  struct mallinfo after;
#endif
  struct stat buf;

  /* A FIFO with a hard link keeps its buffer while the hard link names it,
   * and the buffer goes with the last name.  st_nlink counts the names
   * that are left.  The case does not open the FIFO.
   */

  unlink(FIFOLINK_PATH_A);
  unlink(FIFOLINK_PATH_B);
#ifndef FIFOLINK_NO_MALLINFO
  get_mem_info(&before);
#endif

  assert_int_equal(mkfifo(FIFOLINK_PATH_A, 0666), 0);
  assert_int_equal(link(FIFOLINK_PATH_A, FIFOLINK_PATH_B), 0);
  assert_int_equal(stat(FIFOLINK_PATH_A, &buf), 0);
  assert_int_equal(buf.st_nlink, 2);
  assert_int_equal(stat(FIFOLINK_PATH_B, &buf), 0);
  assert_int_equal(buf.st_nlink, 2);

  assert_int_equal(unlink(FIFOLINK_PATH_A), 0);
  assert_int_equal(stat(FIFOLINK_PATH_B, &buf), 0);
  assert_int_equal(buf.st_nlink, 1);
#ifndef FIFOLINK_NO_MALLINFO
  get_mem_info(&mid);
#endif

  assert_int_equal(unlink(FIFOLINK_PATH_B), 0);
#ifndef FIFOLINK_NO_MALLINFO
  get_mem_info(&after);

  assert_true(mid.uordblks >= before.uordblks + CONFIG_DEV_FIFO_SIZE);
  assert_true(after.uordblks <= before.uordblks + FIFOLINK_SLACK);
#endif
}

#endif /* CONFIG_PIPES */
