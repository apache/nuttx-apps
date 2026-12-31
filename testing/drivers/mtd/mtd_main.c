/****************************************************************************
 * apps/testing/drivers/mtd/mtd_main.c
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

#include <sys/ioctl.h>
#include <sys/param.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nuttx/drivers/rwbuffer.h>
#include <nuttx/fs/ioctl.h>
#include <nuttx/fs/loopmtd.h>
#include <nuttx/mtd/configdata.h>
#include <nuttx/mtd/mtd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* sector512 needs erase blocks that are larger than a sector */

#if defined(CONFIG_MTD_SECT512) && CONFIG_RAMMTD_ERASESIZE > 512 && \
    CONFIG_RAMMTD_ERASESIZE % 512 == 0
#  define HAVE_SECT512
#endif

#if defined(CONFIG_MTD_WRBUFFER) && defined(CONFIG_MTD_READAHEAD)
#  define HAVE_MTD_RWB
#endif

/* MTD_CONFIG_NVS writes to the device when it is registered */

#if defined(CONFIG_MTD_LOOP) && defined(CONFIG_MTD_CONFIG)
#  define HAVE_LOOP
#endif

#if defined(CONFIG_MTD_PARTITION) || defined(HAVE_SECT512) || \
    defined(HAVE_MTD_RWB)
#  define HAVE_RAM
#endif

#define NEBLOCKS       4
#define ERASESIZE      CONFIG_RAMMTD_ERASESIZE
#define FLASHSIZE      (NEBLOCKS * ERASESIZE)
#define BUFFERSIZE     MAX(ERASESIZE, 2048)

#define RWB_BLKSIZE    16
#define RWB_NBLOCKS    64
#define RWB_WRMAX      8

#define LOOP_NEBLOCKS  4
#define LOOP_ERASESIZE 1024
#define LOOP_DEV       "/dev/mtdtest"

/* Leaves the function: a test that has to clean up does it in the caller */

#define CHECK(cond) \
  do \
    { \
      if (!(cond)) \
        { \
          printf("  ERROR: line %d: %s\n", __LINE__, #cond); \
          return ERROR; \
        } \
    } \
  while (0)

/****************************************************************************
 * Private Types
 ****************************************************************************/

typedef CODE int (*testcase_t)(void);

/****************************************************************************
 * Private Data
 ****************************************************************************/

static uint8_t g_buffer[BUFFERSIZE];

static FAR const char *g_filter;        /* Run only this test */
static int g_nrun;                      /* Number of tests that ran */
static int g_nerrors;                   /* Number of tests that failed */

/* There is no function to remove a partition, a sector512 or a rwbuffer
 * device.  Create each device once and use it again in the next run.
 */

#ifdef HAVE_RAM
static uint8_t g_flash[FLASHSIZE];
static FAR struct mtd_dev_s *g_ram;
#endif

#ifdef HAVE_SECT512
static FAR struct mtd_dev_s *g_s512;
#endif

#ifdef CONFIG_MTD_PARTITION
static FAR struct mtd_dev_s *g_part;
#endif

#ifdef HAVE_MTD_RWB
static FAR struct mtd_dev_s *g_rwb;
#endif

#ifdef CONFIG_DRVR_WRITEBUFFER
static uint8_t g_media[RWB_NBLOCKS * RWB_BLKSIZE];
static uint8_t g_guarded[2 * RWB_WRMAX * RWB_BLKSIZE];
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#ifdef HAVE_RAM
static int ram_setup(void)
{
  if (g_ram == NULL)
    {
      g_ram = rammtd_initialize(g_flash, FLASHSIZE);
    }

  CHECK(g_ram != NULL);
  return OK;
}
#endif

#ifdef HAVE_SECT512
/* The value at each offset: neighbouring sectors have different content */

static uint8_t pattern(size_t offset)
{
  return (offset >> 9) * 31 + offset;
}

static int sect512_setup(void)
{
  size_t i;

  CHECK(ram_setup() == OK);
  if (g_s512 == NULL)
    {
      g_s512 = s512_initialize(g_ram);
    }

  CHECK(g_s512 != NULL);

  /* Move the cache to the last erase block, the tests use the first ones */

  CHECK(MTD_BREAD(g_s512, FLASHSIZE / 512 - 1, 1, g_buffer) == 1);

  for (i = 0; i < FLASHSIZE; i++)
    {
      g_flash[i] = pattern(i);
    }

  return OK;
}

/* A read that crosses a sector must continue in the next sector */

static int test_sect512_read(void)
{
  size_t i;

  CHECK(sect512_setup() == OK);
  CHECK(MTD_READ(g_s512, 100, 1500, g_buffer) == 1500);
  for (i = 0; i < 1500; i++)
    {
      CHECK(g_buffer[i] == pattern(100 + i));
    }

  return OK;
}

/* The device must stay usable after a bulk erase */

static int test_sect512_bulkerase(void)
{
  size_t i;

  CHECK(sect512_setup() == OK);
  CHECK(MTD_BREAD(g_s512, 0, 1, g_buffer) == 1);
  CHECK(MTD_IOCTL(g_s512, MTDIOC_BULKERASE, 0) >= 0);
  CHECK(MTD_BREAD(g_s512, 0, 1, g_buffer) == 1);
  for (i = 0; i < 512; i++)
    {
      CHECK(g_buffer[i] == CONFIG_RAMMTD_ERASESTATE);
    }

  return OK;
}

#ifndef CONFIG_MTD_SECT512_READONLY
static ssize_t fail_bwrite(FAR struct mtd_dev_s *dev, off_t startblock,
                           size_t nblocks, FAR const uint8_t *buffer)
{
  return -EIO;
}

static int sect512_werror(void)
{
  CHECK(MTD_BWRITE(g_s512, 0, 1, g_buffer) < 0);
  CHECK(MTD_ERASE(g_s512, 0, 1) < 0);
  return OK;
}

/* A write that the lower device refuses must not be reported as done */

static int test_sect512_werror(void)
{
  CODE ssize_t (*bwrite)(FAR struct mtd_dev_s *dev, off_t startblock,
                         size_t nblocks, FAR const uint8_t *buffer);
  int ret;

  CHECK(sect512_setup() == OK);
  CHECK(MTD_BREAD(g_s512, 0, 1, g_buffer) == 1);

  bwrite        = g_ram->bwrite;
  g_ram->bwrite = fail_bwrite;
  ret           = sect512_werror();
  g_ram->bwrite = bwrite;

  /* The next write works again and leaves no unwritten data in the cache */

  CHECK(MTD_BWRITE(g_s512, 0, 1, g_buffer) == 1);
  return ret;
}
#endif
#endif /* HAVE_SECT512 */

#ifdef CONFIG_MTD_PARTITION
/* A byte access must not reach the partition that follows */

static int test_partition_end(void)
{
  CHECK(ram_setup() == OK);
  if (g_part == NULL)
    {
      g_part = mtd_partition(g_ram, 0, ERASESIZE / CONFIG_RAMMTD_BLOCKSIZE);
    }

  CHECK(g_part != NULL);

  memset(g_flash, CONFIG_RAMMTD_ERASESTATE, FLASHSIZE);
  CHECK(MTD_READ(g_part, 0, ERASESIZE, g_buffer) == ERASESIZE);
  CHECK(MTD_READ(g_part, ERASESIZE - 1, 1, g_buffer) == 1);

#ifdef CONFIG_MTD_BYTE_WRITE
  g_buffer[0] = 0x5a;
  g_buffer[1] = 0x5a;
  CHECK(MTD_WRITE(g_part, ERASESIZE - 1, 1, g_buffer) == 1);
  MTD_WRITE(g_part, ERASESIZE - 1, 2, g_buffer);
  printf("  first byte of the next partition: %02x\n", g_flash[ERASESIZE]);
  CHECK(g_flash[ERASESIZE] == CONFIG_RAMMTD_ERASESTATE);
#endif

  CHECK(MTD_READ(g_part, ERASESIZE - 1, 2, g_buffer) < 0);
  return OK;
}
#endif

#ifdef CONFIG_DRVR_WRITEBUFFER
static ssize_t rwb_test_reload(FAR void *dev, FAR uint8_t *buffer,
                               off_t startblock, size_t nblocks)
{
  memcpy(buffer, &g_media[startblock * RWB_BLKSIZE], nblocks * RWB_BLKSIZE);
  return nblocks;
}

static ssize_t rwb_test_flush(FAR void *dev, FAR const uint8_t *buffer,
                              off_t startblock, size_t nblocks)
{
  memcpy(&g_media[startblock * RWB_BLKSIZE], buffer, nblocks * RWB_BLKSIZE);
  return nblocks;
}

static int rwb_write_twice(FAR struct rwbuffer_s *rwb,
                           off_t start1, size_t nblocks1,
                           off_t start2, size_t nblocks2)
{
  memset(g_buffer, 0x11, nblocks1 * RWB_BLKSIZE);
  CHECK(rwb_write(rwb, start1, nblocks1, g_buffer) == nblocks1);
  memset(g_buffer, 0x22, nblocks2 * RWB_BLKSIZE);
  CHECK(rwb_write(rwb, start2, nblocks2, g_buffer) == nblocks2);
  return OK;
}

/* Write nblocks1 at start1, then nblocks2 at start2, and check that the
 * media holds both and that nothing before the write buffer changed.
 */

static int rwb_test_overlap(off_t start1, size_t nblocks1,
                            off_t start2, size_t nblocks2)
{
  struct rwbuffer_s rwb;
  FAR uint8_t *saved;
  size_t i;
  int flushed;
  int ret;

  memset(g_media, 0, sizeof(g_media));
  memset(g_guarded, 0xee, sizeof(g_guarded));
  memset(&rwb, 0, sizeof(rwb));

  rwb.blocksize     = RWB_BLKSIZE;
  rwb.nblocks       = RWB_NBLOCKS;
  rwb.wrmaxblocks   = RWB_WRMAX;
  rwb.wralignblocks = RWB_WRMAX;
  rwb.dev           = &rwb;
  rwb.wrflush       = rwb_test_flush;
  rwb.rhreload      = rwb_test_reload;
  CHECK(rwb_initialize(&rwb) == OK);

  /* Use a write buffer with a guard area in front of it */

  saved        = rwb.wrbuffer;
  rwb.wrbuffer = &g_guarded[RWB_WRMAX * RWB_BLKSIZE];

  ret          = rwb_write_twice(&rwb, start1, nblocks1, start2, nblocks2);
  flushed      = rwb_flush(&rwb);

  rwb.wrbuffer = saved;
  rwb_uninitialize(&rwb);

  CHECK(ret == OK && flushed == OK);

  for (i = 0; i < RWB_WRMAX * RWB_BLKSIZE; i++)
    {
      CHECK(g_guarded[i] == 0xee);
    }

  for (i = 0; i < RWB_NBLOCKS; i++)
    {
      uint8_t expected = 0;

      if (i >= start2 && i < start2 + nblocks2)
        {
          expected = 0x22;
        }
      else if (i >= start1 && i < start1 + nblocks1)
        {
          expected = 0x11;
        }

      if (g_media[i * RWB_BLKSIZE] != expected)
        {
          printf("  ERROR: block %zu is %02x, expected %02x\n",
                 i, g_media[i * RWB_BLKSIZE], expected);
          return ERROR;
        }
    }

  return OK;
}

/* The new write covers the buffered blocks and ends at the same block */

static int test_rwb_sameend(void)
{
  return rwb_test_overlap(8, 4, 6, 6);
}

/* The new write is too big for the buffer and ends inside of it */

static int test_rwb_bigwrite(void)
{
  return rwb_test_overlap(16, 8, 4, 16);
}
#endif

#ifdef HAVE_MTD_RWB
static int rwb_readwrite(void)
{
  CHECK(MTD_BREAD(g_rwb, 0, 1, g_buffer) == 1);
  CHECK(g_buffer[0] == CONFIG_RAMMTD_ERASESTATE);
  memset(g_buffer, 0x5a, CONFIG_RAMMTD_BLOCKSIZE);
  CHECK(MTD_BWRITE(g_rwb, 0, 1, g_buffer) == 1);
  g_buffer[0] = 0;
  CHECK(MTD_BREAD(g_rwb, 0, 1, g_buffer) == 1);
  CHECK(g_buffer[0] == 0x5a);
  return OK;
}

/* A write to blocks that are in the read-ahead buffer must return */

static int test_rwb_readwrite(void)
{
  int ret;

  CHECK(ram_setup() == OK);
  if (g_rwb == NULL)
    {
      g_rwb = mtd_rwb_initialize(g_ram);
    }

  CHECK(g_rwb != NULL);

  /* The erase also drops the buffered data.  Without the second one, it
   * would be written to the RAM later, during another test.
   */

  CHECK(MTD_ERASE(g_rwb, 0, NEBLOCKS) >= 0);
  ret = rwb_readwrite();
  CHECK(MTD_ERASE(g_rwb, 0, NEBLOCKS) >= 0);
  return ret;
}
#endif

#ifdef HAVE_LOOP
static int loop_erase(int fd, FAR const char *path)
{
  struct mtd_losetup_s setup;
  int loop;
  int ret;
  int i;

  memset(g_buffer, 0, LOOP_ERASESIZE);
  for (i = 0; i < LOOP_NEBLOCKS; i++)
    {
      CHECK(write(fd, g_buffer, LOOP_ERASESIZE) == LOOP_ERASESIZE);
    }

  memset(&setup, 0, sizeof(setup));
  setup.devname    = LOOP_DEV;
  setup.filename   = path;
  setup.erasesize  = LOOP_ERASESIZE;
  setup.sectsize   = 512;
  setup.offset     = LOOP_ERASESIZE;
  setup.configdata = 2;

  loop = open("/dev/loopmtd", O_RDONLY);
  CHECK(loop >= 0);
  ret = ioctl(loop, MTD_LOOPIOC_SETUP, (unsigned long)((uintptr_t)&setup));
  close(loop);
  CHECK(ret >= 0);

  /* MTD_LOOPIOC_TEARDOWN does not accept a device with config data.  This
   * removes the device, but not the small file MTD structure below it.
   */

  CHECK(mtdconfig_unregister_by_path(LOOP_DEV) >= 0);

  /* The byte before the device is kept, the last one in it is erased */

  CHECK(pread(fd, g_buffer, 1, LOOP_ERASESIZE - 1) == 1);
  CHECK(pread(fd, &g_buffer[1], 1, 2 * LOOP_ERASESIZE - 1) == 1);
  printf("  before %02x, last byte of the first block %02x\n",
         g_buffer[0], g_buffer[1]);
  CHECK(g_buffer[0] == 0);
  CHECK(g_buffer[1] == CONFIG_FILEMTD_ERASESTATE);
  return OK;
}

/* "Erase before register" must erase the device, not a range after it */

static int test_loop_erase(void)
{
  char path[] = CONFIG_LIBC_TMPDIR "/mtd_testXXXXXX";
  int ret;
  int fd;

  CHECK(access(LOOP_DEV, F_OK) < 0);
  fd = mkstemp(path);
  CHECK(fd >= 0);

  ret = loop_erase(fd, path);

  /* The file MTD keeps the file open: free the data of the file */

  ftruncate(fd, 0);
  close(fd);
  unlink(path);
  return ret;
}
#endif

/* Run a test if it is selected */

static void run(FAR const char *name, testcase_t func)
{
  int ret;

  if (g_filter != NULL && strcmp(g_filter, name) != 0)
    {
      return;
    }

  printf("%s\n", name);
  ret = func();
  printf("%s: %s\n", name, ret < 0 ? "FAILED" : "OK");
  g_nerrors += ret < 0;
  g_nrun++;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  g_filter  = argc > 1 ? argv[1] : NULL;
  g_nrun    = 0;
  g_nerrors = 0;

#ifdef CONFIG_MTD_PARTITION
  run("partition_end", test_partition_end);
#endif
#ifdef CONFIG_DRVR_WRITEBUFFER
  run("rwb_sameend", test_rwb_sameend);
  run("rwb_bigwrite", test_rwb_bigwrite);
#endif
#ifdef HAVE_MTD_RWB
  run("rwb_readwrite", test_rwb_readwrite);
#endif
#ifdef HAVE_LOOP
  run("loop_erase", test_loop_erase);
#endif
#ifdef HAVE_SECT512
  run("sect512_read", test_sect512_read);
#ifndef CONFIG_MTD_SECT512_READONLY
  run("sect512_werror", test_sect512_werror);
#endif
  run("sect512_bulkerase", test_sect512_bulkerase);
#endif

  if (g_nrun == 0)
    {
      printf("mtd_test: no test \"%s\" in this configuration\n",
             g_filter != NULL ? g_filter : "");
      return EXIT_FAILURE;
    }

  printf("mtd_test: %d errors\n", g_nerrors);
  return g_nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
