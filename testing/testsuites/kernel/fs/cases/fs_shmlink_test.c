/****************************************************************************
 * apps/testing/testsuites/kernel/fs/cases/fs_shmlink_test.c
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
#include <fcntl.h>
#include <malloc.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>
#include "fstest.h"

#ifdef CONFIG_FS_SHMFS

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define SHMLINK_NAME_A  "shmlink_a"
#define SHMLINK_NAME_B  "shmlink_b"
#define SHMLINK_PATH_A  CONFIG_FS_SHMFS_VFS_PATH "/" SHMLINK_NAME_A
#define SHMLINK_PATH_B  CONFIG_FS_SHMFS_VFS_PATH "/" SHMLINK_NAME_B
#define SHMLINK_SIZE    (64 * 1024)
#define SHMLINK_SLACK   (4 * 1024)

/* mallinfo() sees the memory of a shm object only when it comes from the
 * user heap: not in a kernel build, and not from a separate kernel or
 * file system heap in a flat build.
 */

#if defined(CONFIG_BUILD_KERNEL) || \
    (defined(CONFIG_BUILD_FLAT) && (defined(CONFIG_MM_KERNEL_HEAP) || \
     (defined(CONFIG_FS_HEAPSIZE) && CONFIG_FS_HEAPSIZE > 0)))
#  define SHMLINK_NO_MALLINFO
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_fs_shmlink01
 ****************************************************************************/

void test_nuttx_fs_shmlink01(FAR void **state)
{
#ifdef SHMLINK_NO_MALLINFO
  skip();
#else
  struct mallinfo before;
  struct mallinfo after;
  FAR char *map;
  char buf[4];
  int fd;

  /* A shm object with a hard link keeps its data until its last name
   * goes, and then its memory goes too.
   */

  shm_unlink(SHMLINK_NAME_A);
  shm_unlink(SHMLINK_NAME_B);
  get_mem_info(&before);

  fd = shm_open(SHMLINK_NAME_A, O_RDWR | O_CREAT | O_EXCL, 0600);
  assert_true(fd >= 0);
  assert_int_equal(ftruncate(fd, SHMLINK_SIZE), 0);
  map = mmap(NULL, SHMLINK_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  assert_true(map != MAP_FAILED);
  memcpy(map, "shm", 4);
  assert_int_equal(link(SHMLINK_PATH_A, SHMLINK_PATH_B), 0);

  assert_int_equal(shm_unlink(SHMLINK_NAME_A), 0);
  assert_int_equal(close(fd), 0);
  assert_int_equal(munmap(map, SHMLINK_SIZE), 0);

  fd = shm_open(SHMLINK_NAME_B, O_RDONLY, 0);
  assert_true(fd >= 0);
  assert_int_equal(read(fd, buf, sizeof(buf)), sizeof(buf));
  assert_int_equal(close(fd), 0);
  assert_string_equal(buf, "shm");

  assert_int_equal(shm_unlink(SHMLINK_NAME_B), 0);
  get_mem_info(&after);
  assert_true(after.uordblks <= before.uordblks + SHMLINK_SLACK);
#endif
}

#endif /* CONFIG_FS_SHMFS */
