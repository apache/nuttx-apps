/****************************************************************************
 * apps/testing/drivers/dmabuf_heaptest/heaptest.c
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

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/types.h>

#include <nuttx/dma-buf.h>
#include <nuttx/dma-heap.h>

#include "heaptest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define DEVPATH "/dev/dma_heap"
#define ONE_MEG (1024 * 1024)

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int dmabuf_heap_open(FAR char *name)
{
  char buf[PATH_MAX];
  int fd;

  snprintf(buf, PATH_MAX, "%s/%s", DEVPATH, name);
  fd = open(buf, O_RDWR);
  if (fd < 0)
    {
      printf("open %s failed!\n", buf);
    }

  return fd;
}

static int dmabuf_heap_alloc_fdflags(int fd, size_t len,
                                     unsigned int fd_flags,
                                     unsigned int heap_flags,
                                     FAR int *dmabuf_fd)
{
  struct dma_heap_allocation_data data =
    {
      .len = len,
      .fd = 0,
      .fd_flags = fd_flags,
      .heap_flags = heap_flags,
    };

  int ret;

  if (!dmabuf_fd)
    {
      return -EINVAL;
    }

  ret = ioctl(fd, DMA_BUF_HEAP_IOCTL_ALLOC, &data);
  if (ret < 0)
    {
      return ret;
    }

  *dmabuf_fd = (int)data.fd;
  return ret;
}

static int dmabuf_heap_alloc(int fd, size_t len, unsigned int flags,
                             FAR int *dmabuf_fd)
{
  return dmabuf_heap_alloc_fdflags(fd, len, O_RDWR | O_CLOEXEC, flags,
                                   dmabuf_fd);
}

static int dmabuf_sync(int fd, int start_stop)
{
  struct dma_buf_sync sync =
    {
      .flags = start_stop | DMA_BUF_SYNC_RW,
    };

  return ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
}

static int test_alloc_and_import(FAR char *heap_name)
{
  FAR const char *teststr = "/dev/fake_dmabuf_importer";
  struct fake_importer_handle_s arg;
  int importer_fd = -1;
  int dmabuf_fd = -1;
  FAR void *p = NULL;
  int heap_fd;
  int ret;

  heap_fd = dmabuf_heap_open(heap_name);
  if (heap_fd < 0)
    {
      return -1;
    }

  printf("  Testing allocation and importing:  ");
  ret = dmabuf_heap_alloc(heap_fd, ONE_MEG, 0, &dmabuf_fd);
  if (ret)
    {
      printf("FAIL (Allocation Failed!)\n");
      ret = -1;
      goto out;
    }

  /* mmap and write a simple pattern */

  p = mmap(NULL, ONE_MEG, PROT_READ | PROT_WRITE, MAP_SHARED,
           dmabuf_fd, 0);
  if (p == MAP_FAILED)
    {
      printf("FAIL (mmap() failed)\n");
      ret = -1;
      goto out;
    }

  dmabuf_sync(dmabuf_fd, DMA_BUF_SYNC_START);
  memset(p, 1, ONE_MEG / 2);
  memset((FAR char *)p + ONE_MEG / 2, 0, ONE_MEG / 2);
  dmabuf_sync(dmabuf_fd, DMA_BUF_SYNC_END);

  importer_fd = open(teststr, O_RDWR);
  if (importer_fd < 0)
    {
      ret = importer_fd;
      printf("(Could not open test driver- skipping):  ");
      goto out;
    }
  else
    {
      arg.dmabuf_fd = dmabuf_fd;
      ret = ioctl(importer_fd, DMA_BUF_IOCTL_TEST_FD, &arg);
      if (ret < 0)
        {
          printf("FAIL (Failed to import buffer)\n");
          goto out;
        }
    }

  dmabuf_sync(dmabuf_fd, DMA_BUF_SYNC_START);
  memset(p, 0xff, ONE_MEG);
  dmabuf_sync(dmabuf_fd, DMA_BUF_SYNC_END);

  ret = ioctl(importer_fd, DMA_BUF_IOCTL_TEST_FD_CLOSE, arg.handle);
  printf(" OK\n");

out:
  if (p != NULL)
    {
      munmap(p, ONE_MEG);
    }

  if (importer_fd >= 0)
    {
      close(importer_fd);
    }

  if (dmabuf_fd >= 0)
    {
      close(dmabuf_fd);
    }

  if (heap_fd >= 0)
    {
      close(heap_fd);
    }

  return ret;
}

static int test_alloc_zeroed(char *heap_name, size_t size)
{
  int dmabuf_fd[32];
  int heap_fd = -1;
  void *p = NULL;
  char *c;
  int ret;
  int i;
  int j;

  printf("  Testing alloced %ldk buffers are zeroed:  ", size / 1024);
  heap_fd = dmabuf_heap_open(heap_name);
  if (heap_fd < 0)
    {
      return -1;
    }

  /* Allocate and fill a bunch of buffers */

  for (i = 0; i < 32; i++)
    {
      ret = dmabuf_heap_alloc(heap_fd, size, 0, &dmabuf_fd[i]);
      if (ret < 0)
        {
          printf("FAIL (Allocation (%i) failed)\n", i);
          goto out;
        }

      /* mmap and fill with simple pattern */

      p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED,
               dmabuf_fd[i], 0);
      if (p == MAP_FAILED)
        {
          printf("FAIL (mmap() failed!)\n");
          ret = -1;
          goto out;
        }

      dmabuf_sync(dmabuf_fd[i], DMA_BUF_SYNC_START);
      memset(p, 0xff, size);
      dmabuf_sync(dmabuf_fd[i], DMA_BUF_SYNC_END);

      munmap(p, size);
    }

  /* close them all */

  for (i = 0; i < 32; i++)
    {
      close(dmabuf_fd[i]);
    }

  /* Allocate and validate all buffers are zeroed */

  for (i = 0; i < 32; i++)
    {
      ret = dmabuf_heap_alloc(heap_fd, size, 0, &dmabuf_fd[i]);
      if (ret < 0)
        {
          printf("FAIL (Allocation (%i) failed)\n", i);
          goto out;
        }

      /* mmap and validate everything is zero */

      p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED,
               dmabuf_fd[i], 0);
      if (p == MAP_FAILED)
        {
          printf("FAIL (mmap() failed!)\n");
          ret = -1;
          goto out;
        }

      dmabuf_sync(dmabuf_fd[i], DMA_BUF_SYNC_START);
      c = (FAR char *)p;
      for (j = 0; j < size; j++)
        {
          if (c[j] != 0)
            {
              printf("FAIL (Allocated buffer not zeroed @ %i)\n", j);
              break;
            }
        }

      dmabuf_sync(dmabuf_fd[i], DMA_BUF_SYNC_END);
      munmap(p, size);
    }

  /* close them all */

  for (i = 0; i < 32; i++)
    {
      close(dmabuf_fd[i]);
    }

  close(heap_fd);
  printf("OK\n");
  return 0;

out:
  while (i > 0)
    {
      close(dmabuf_fd[i]);
      i--;
    }

  close(heap_fd);
  return ret;
}

static int test_alloc_errors(FAR char *heap_name)
{
  int dmabuf_fd = -1;
  int heap_fd;
  int ret;

  heap_fd = dmabuf_heap_open(heap_name);
  if (heap_fd < 0)
    {
      return -1;
    }

  printf("  Testing expected error cases:  ");
  ret = dmabuf_heap_alloc(0, ONE_MEG, 0x111111, &dmabuf_fd);
  if (!ret)
    {
      printf("FAIL (Did not see expected error (invalid fd)!)\n");
      ret = -1;
      goto out;
    }

  ret = dmabuf_heap_alloc(heap_fd, ONE_MEG, 0x111111, &dmabuf_fd);
  if (!ret)
    {
      printf("FAIL (Did not see expected error (invalid heap flags)!)\n");
      ret = -1;
      goto out;
    }

  ret = dmabuf_heap_alloc_fdflags(heap_fd, ONE_MEG,
                                  ~(O_RDWR | O_CLOEXEC), 0, &dmabuf_fd);
  if (!ret)
    {
      printf("FAIL (Did not see expected error (invalid fd flags)!)\n");
      ret = -1;
      goto out;
    }

  printf("OK\n");
  ret = 0;

out:
  if (dmabuf_fd >= 0)
    {
      close(dmabuf_fd);
    }

  if (heap_fd >= 0)
    {
      close(heap_fd);
    }

  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char **argv)
{
  FAR struct dirent *dir;
  FAR DIR *d;
  int ret;

  ret = fake_importer_register();
  if (ret < 0)
    {
      printf("Failed to register fake importer: %d\n", ret);
      return ret;
    }

  d = opendir(DEVPATH);
  if (d == NULL)
    {
      printf("No %s directory?\n", DEVPATH);
      return -1;
    }

  while ((dir = readdir(d)) != NULL)
    {
      if (strncmp(dir->d_name, ".", 2) == 0)
        {
          continue;
        }

      if (strncmp(dir->d_name, "..", 3) == 0)
        {
          continue;
        }

      printf("Testing heap: %s\n", dir->d_name);
      printf("=======================================\n");
      ret = test_alloc_and_import(dir->d_name);
      if (ret)
        {
          break;
        }

      ret = test_alloc_zeroed(dir->d_name, 4 * 1024);
      if (ret)
        {
          break;
        }

      ret = test_alloc_zeroed(dir->d_name, ONE_MEG);
      if (ret)
        {
          break;
        }

      ret = test_alloc_errors(dir->d_name);
      if (ret)
        {
          break;
        }
    }

  closedir(d);
  return ret;
}
