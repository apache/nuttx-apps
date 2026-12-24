/****************************************************************************
 * apps/testing/libc/typed_mem/typed_mem_main.c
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

#include <sys/mman.h>
#include <sys/types.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Print the result of one check.  Return the number of errors. */

static int check(FAR const char *name, bool ok, int ret)
{
  if (!ok)
    {
      printf("ERROR: %s: returned %d\n", name, ret);
      return 1;
    }

  printf("%s: OK\n", name);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct posix_typed_mem_info info;
  size_t contig_len;
  off_t off;
  int nerrors = 0;
  int fd;
  int ret;

  printf("typed memory test\n");

  /* NuttX does not support typed memory objects */

  nerrors += check("sysconf", sysconf(_SC_TYPED_MEMORY_OBJECTS) == -1, 0);

  errno = 0;
  fd = posix_typed_mem_open("/typed_mem_test", O_RDWR,
                            POSIX_TYPED_MEM_ALLOCATE);
  nerrors += check("posix_typed_mem_open", fd == -1 && errno == ENOSYS,
                   fd);

  /* These two return the error number instead of setting errno */

  ret = posix_typed_mem_get_info(0, &info);
  nerrors += check("posix_typed_mem_get_info", ret == ENOSYS, ret);

  ret = posix_mem_offset(&info, sizeof(info), &off, &contig_len, &fd);
  nerrors += check("posix_mem_offset", ret == ENOSYS, ret);

  printf("typed memory test: %d errors\n", nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
