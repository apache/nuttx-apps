/****************************************************************************
 * apps/testing/mm/iob/iob_main.c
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
#include <nuttx/sched.h>

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nuttx/mm/iob.h>

#include "iob_refs.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define MAGIC_NUMBER1  47
#define MAGIC_NUMBER2  49
#define MAGIC_NUMBER3  37

#ifdef CONFIG_BMP
#  define IOB_TEST_BUFSIZE   CONFIG_IOB_BUFSIZE1_CPU0
#  define IOB_TEST_NBUFFERS  CONFIG_IOB_NBUFFERS1_CPU0
#else
#  define IOB_TEST_BUFSIZE   CONFIG_IOB_BUFSIZE
#  define IOB_TEST_NBUFFERS  CONFIG_IOB_NBUFFERS
#endif

#define IOB_TOTAL_BUFFER_SIZE (IOB_TEST_BUFSIZE * IOB_TEST_NBUFFERS)
#define IOB_TEST_BUFFER_SIZE  (IOB_TOTAL_BUFFER_SIZE - MAGIC_NUMBER1)

#define TEST_COUNT 10000
#define TEST_DATA_SIZE 256
#define TEST_PATTERN_1 0xAA
#define TEST_PATTERN_2 0x55

/* create_iob_chain() puts CHAIN_IOB_NBYTES bytes in each IOB of a chain */

#define CHAIN_IOB_NBYTES 16

/* Test 10 builds four chains of 3, 2, 3 and 1 IOBs */

#define POINTER_FLAGS_NIOBS 9
#define POINTER_FLAGS_NBYTES (POINTER_FLAGS_NIOBS * CHAIN_IOB_NBYTES)

/****************************************************************************
 * Private Data
 ****************************************************************************/

static uint8_t g_buffer1[IOB_TOTAL_BUFFER_SIZE];
static uint8_t g_buffer2[IOB_TOTAL_BUFFER_SIZE];
static uint8_t g_iob_buffer1[IOB_TOTAL_BUFFER_SIZE];
static uint8_t g_iob_buffer2[IOB_TOTAL_BUFFER_SIZE];
static int failed_count[2];
static int success_count[2];
static int g_test_count = TEST_COUNT;
static FAR struct iob_s *g_extra[IOB_TEST_NBUFFERS];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: print_iob_chain
 *
 * Description:
 *   Print the structure of an IOB chain with addresses and flags
 *
 ****************************************************************************/

static void print_iob_chain(FAR struct iob_s *iob, const char *label)
{
  FAR struct iob_s *current;
  int count = 0;

  printf("\n%s:\n", label);

  if (iob == NULL)
    {
      printf("  (empty)\n");
      return;
    }

  current = iob;
  while (current != NULL)
    {
      printf("  [%d] IOB=%p, io_flink=%p, flags=0x%x, CHAIN_END=%d, "
             "next=%p\n", count, current, current->io_flink,
             (int)IOB_FLAG_GET(current),
             IOB_FLAG_TEST(current, IOB_CHAIN_END) ? 1 : 0,
             IOB_LINK_GET(current));

      count++;
      current = IOB_LINK_GET(current);

      /* Safety check to prevent infinite loop */

      if (count > 100)
        {
          printf("  ... (stopped at 100 to prevent infinite loop)\n");
          break;
        }
    }

  printf("  Total IOBs in chain: %d\n", count);
}

/****************************************************************************
 * Name: print_iob_queue
 *
 * Description:
 *   Print the entire queue structure showing all chains with their flags
 *
 ****************************************************************************/

static void print_iob_queue(FAR struct iob_queue_s *queue, const char *label)
{
  FAR struct iob_s *chain_head;
  FAR struct iob_s *current;
  int chain_num = 0;
  int iob_num;

  printf("\n========================================\n");
  printf("%s:\n", label);
  printf("========================================\n");
  printf("Queue: qh_head=%p, qh_tail=%p\n", queue->qh_head, queue->qh_tail);

  if (IOB_QEMPTY(queue))
    {
      printf("  (empty queue)\n");
      printf("========================================\n");
      return;
    }

  chain_head = queue->qh_head;

  while (chain_head != NULL)
    {
      printf("\nChain #%d (head=%p):\n", chain_num, chain_head);

      current = chain_head;
      iob_num = 0;

      /* Print all IOBs in this chain */

      while (current != NULL)
        {
          printf("  [%d.%d] IOB=%p, io_flink=%p (raw), ",
                 chain_num, iob_num, current, current->io_flink);
          printf("flags=0x%x, CHAIN_END=%d, next=%p\n",
                 (int)IOB_FLAG_GET(current),
                 IOB_FLAG_TEST(current, IOB_CHAIN_END) ? 1 : 0,
                 IOB_LINK_GET(current));

          /* If this IOB has CHAIN_END flag, next pointer is the next chain */

          if (IOB_FLAG_TEST(current, IOB_CHAIN_END))
            {
              chain_head = IOB_LINK_GET(current);
              printf("  -> End of chain (next chain at %p)\n",
                     chain_head);
              break;
            }

          current = IOB_LINK_GET(current);
          iob_num++;

          /* Safety check */

          if (iob_num > 50)
            {
              printf("  ... (stopped to prevent infinite loop)\n");
              break;
            }
        }

      chain_num++;

      /* Safety check */

      if (chain_num > 20)
        {
          printf("\n... (stopped at 20 chains)\n");
          break;
        }
    }

  printf("\nTotal chains in queue: %d\n", chain_num);
  printf("========================================\n");
}

/****************************************************************************
 * Name: create_iob_chain
 *
 * Description:
 *   Create a chain of IOBs with specified length
 *
 ****************************************************************************/

static FAR struct iob_s *create_iob_chain(int length, uint8_t pattern)
{
  FAR struct iob_s *head = NULL;
  FAR struct iob_s *iob;
  uint8_t data[CHAIN_IOB_NBYTES];
  int i;

  if (length <= 0)
    {
      return NULL;
    }

  memset(data, pattern, sizeof(data));

  /* Allocate first IOB */

  head = iob_tryalloc(false);
  if (head == NULL)
    {
      printf("ERROR: Failed to allocate first IOB in chain\n");
      return NULL;
    }

  /* Add minimal data to first IOB */

  head->io_len = sizeof(data);
  head->io_offset = 0;
  head->io_pktlen = sizeof(data);
  memcpy(&head->io_data[0], data, sizeof(data));

  /* Create and concatenate remaining IOBs */

  for (i = 1; i < length; i++)
    {
      iob = iob_tryalloc(false);
      if (iob == NULL)
        {
          printf("ERROR: Failed to allocate IOB %d in chain\n", i);
          iob_free_chain(head);
          return NULL;
        }

      /* Add minimal data to this IOB */

      iob->io_len = sizeof(data);
      iob->io_offset = 0;
      iob->io_pktlen = sizeof(data);
      memcpy(&iob->io_data[0], data, sizeof(data));

      /* Use iob_concat to properly link the IOBs */

      iob_concat(head, iob);
    }

  return head;
}

FAR static void *thread_nothrottled(FAR void *arg)
{
  int idx = (int)(uintptr_t)arg;
  int nbytes;
  int size;
  uint8_t *inbuffer;
  uint8_t *outbuffer;

  printf("thread_nothrottled %d\n", idx);
  inbuffer = ((idx == 0) ? g_buffer1 : g_buffer2);
  outbuffer = ((idx == 0) ? g_iob_buffer1 : g_iob_buffer2);

  /* Other tasks hold part of the pool; size the copy from what is free so
   * the try-copy can complete, keeping two buffers as headroom.
   */

  size = CONFIG_IOB_BUFSIZE * (iob_navail(false) - 2);

  for (int i = 0; i < g_test_count; i++)
    {
      struct iob_s *iob;

      iob = iob_alloc(false);
      if (iob == NULL)
        {
          failed_count[idx]++;
          continue;
        }

      for (int j = 0; j < IOB_TOTAL_BUFFER_SIZE; j++)
        {
          inbuffer[j] = (uint8_t)(i & j & 0xff);
        }

      if (iob_trycopyin(iob, inbuffer, size, 0, false) != size)
        {
          failed_count[idx]++;
          iob_free_chain(iob);
          continue;
        }

      success_count[idx]++;
      nbytes = iob_copyout(outbuffer, iob, IOB_TOTAL_BUFFER_SIZE, 0);
      ASSERT(size == nbytes);

      if (memcmp(inbuffer, outbuffer, nbytes) != 0)
        {
          printf("thread_nothrottled inbuffer does not match outbuffer\n");
          ASSERT(false);
        }

      iob_free_chain(iob);
    }

  return NULL;
}

FAR static void *thread_throttled(FAR void *arg)
{
  int idx = (int)(uintptr_t)arg;
  int nbytes;
  int size;
  uint8_t *inbuffer;
  uint8_t *outbuffer;

  printf("thread_throttled %d\n", idx);
  inbuffer = ((idx == 0) ? g_buffer1 : g_buffer2);
  outbuffer = ((idx == 0) ? g_iob_buffer1 : g_iob_buffer2);

  /* iob_navail(true) already excludes the throttle reserve. */

  size = CONFIG_IOB_BUFSIZE * (iob_navail(true) - 2);

  for (int i = 0; i < g_test_count; i++)
    {
      struct iob_s *iob;

      iob = iob_alloc(true);
      if (iob == NULL)
        {
          failed_count[idx]++;
          continue;
        }

      for (int j = 0; j < IOB_TOTAL_BUFFER_SIZE; j++)
        {
          inbuffer[j] = (uint8_t)(i & j & 0xff);
        }

      if (iob_trycopyin(iob, inbuffer, size, 0, true) != size)
        {
          failed_count[idx]++;
          iob_free_chain(iob);
          continue;
        }

      success_count[idx]++;
      nbytes = iob_copyout(outbuffer, iob, IOB_TOTAL_BUFFER_SIZE, 0);
      ASSERT(size == nbytes);

      if (memcmp(inbuffer, outbuffer, nbytes) != 0)
        {
          printf("thread_throttled inbuffer does not match outbuffer\n");
          ASSERT(false);
        }

      iob_free_chain(iob);
    }

  return NULL;
}

static int test_iob_alloc_free(void)
{
  FAR struct iob_s *iob1;
  FAR struct iob_s *iob2;
  FAR struct iob_s *iob3;
  int initial_count;
  int count;

  printf("\n=== Test 1: IOB Allocation and Free ===\n");

  initial_count = iob_navail(false);
  printf("Initial available IOBs: %d\n", initial_count);

  /* Test tryalloc */

  iob1 = iob_tryalloc(false);
  if (iob1 == NULL)
    {
      printf("ERROR: iob_tryalloc failed\n");
      return -1;
    }

  printf("iob_tryalloc success, iob=%p\n", iob1);
  count = iob_navail(false);
  printf("Available IOBs after tryalloc: %d\n", count);
  ASSERT(count == initial_count - 1);

  /* Test alloc */

  iob2 = iob_alloc(false);
  if (iob2 == NULL)
    {
      printf("ERROR: iob_alloc failed\n");
      iob_free(iob1);
      return -1;
    }

  printf("iob_alloc success, iob=%p\n", iob2);
  count = iob_navail(false);
  printf("Available IOBs after alloc: %d\n", count);
  ASSERT(count == initial_count - 2);

  /* Test free single buffer */

  iob3 = iob_free(iob1);
  ASSERT(iob3 == NULL);  /* Should be NULL since iob1 has no chain */
  count = iob_navail(false);
  printf("Available IOBs after free: %d\n", count);
  ASSERT(count == initial_count - 1);

  iob_free(iob2);
  count = iob_navail(false);
  printf("Available IOBs after second free: %d\n", count);
  ASSERT(count == initial_count);

  printf("Test 1 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_copyin_copyout
 *
 * Description:
 *   Test data copy in and copy out operations
 *
 ****************************************************************************/

static int test_iob_copyin_copyout(void)
{
  FAR struct iob_s *iob;
  uint8_t src_data[TEST_DATA_SIZE];
  uint8_t dest_data[TEST_DATA_SIZE];
  int i;
  int ret;

  printf("\n=== Test 2: IOB Copy In/Out ===\n");

  /* Prepare test data */

  for (i = 0; i < TEST_DATA_SIZE; i++)
    {
      src_data[i] = i & 0xff;
    }

  /* Allocate IOB */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      printf("ERROR: Failed to allocate IOB\n");
      return -1;
    }

  /* Test iob_copyin() */

  ret = iob_copyin(iob, src_data, TEST_DATA_SIZE, 0, false);
  if (ret < 0)
    {
      printf("ERROR: iob_copyin failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  printf("iob_copyin success, copied %d bytes\n", ret);
  printf("IOB packet length: %u\n", iob->io_pktlen);
  ASSERT(iob->io_pktlen == TEST_DATA_SIZE);

  /* Test copyout */

  memset(dest_data, 0, TEST_DATA_SIZE);
  ret = iob_copyout(dest_data, iob, TEST_DATA_SIZE, 0);
  if (ret < 0)
    {
      printf("ERROR: iob_copyout failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  printf("iob_copyout success, copied %d bytes\n", ret);

  /* Verify data integrity */

  if (memcmp(src_data, dest_data, TEST_DATA_SIZE) != 0)
    {
      printf("ERROR: Data mismatch after copy\n");
      iob_free_chain(iob);
      return -1;
    }

  printf("Data integrity verified\n");

  /* Clean up */

  iob_free_chain(iob);
  printf("Test 2 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_queue_operations
 *
 * Description:
 *   Test IOB queue operations (add, remove, peek)
 *
 ****************************************************************************/

static int test_iob_queue_operations(void)
{
  struct iob_queue_s queue;
  FAR struct iob_s *iob1;
  FAR struct iob_s *iob2;
  FAR struct iob_s *iob3;
  FAR struct iob_s *removed;
  FAR struct iob_s *peeked;
  uint8_t data[32];
  unsigned int size;
  unsigned int count;

  printf("\n=== Test 3: IOB Queue Operations ===\n");

  /* Initialize queue */

  IOB_QINIT(&queue);
  ASSERT(IOB_QEMPTY(&queue));
  printf("Queue initialized\n");

  /* Allocate and prepare IOBs */

  iob1 = iob_alloc(false);
  iob2 = iob_alloc(false);
  iob3 = iob_alloc(false);

  if (iob1 == NULL || iob2 == NULL || iob3 == NULL)
    {
      printf("ERROR: Failed to allocate IOBs\n");
      if (iob1)
        {
          iob_free(iob1);
        }

      if (iob2)
        {
          iob_free(iob2);
        }

      if (iob3)
        {
          iob_free(iob3);
        }

      return -1;
    }

  /* Add data to each IOB */

  memset(data, TEST_PATTERN_1, sizeof(data));
  iob_copyin(iob1, data, sizeof(data), 0, false);

  memset(data, TEST_PATTERN_2, sizeof(data));
  iob_copyin(iob2, data, sizeof(data), 0, false);

  memset(data, 0x77, sizeof(data));
  iob_copyin(iob3, data, sizeof(data), 0, false);

  /* Test add_queue */

  iob_add_queue(iob1, &queue);

  printf("Added iob1 to queue\n");

  iob_add_queue(iob2, &queue);

  printf("Added iob2 to queue\n");

  iob_add_queue(iob3, &queue);

  printf("Added iob3 to queue\n");

  /* Test queue size and entry count */

  size = iob_get_queue_size(&queue);
  count = iob_get_queue_entry_count(&queue);
  printf("Queue size: %u bytes, entry count: %u\n", size, count);
  ASSERT(count == 3);
  ASSERT(size == sizeof(data) * 3);

  /* Test peek_queue */

  peeked = iob_peek_queue(&queue);
  if (peeked == NULL)
    {
      printf("ERROR: iob_peek_queue returned NULL\n");
      iob_free_queue(&queue);
      return -1;
    }

  printf("Peeked queue, iob=%p (should be iob1=%p)\n", peeked, iob1);
  ASSERT(peeked == iob1);

  /* Queue should still have same size after peek */

  count = iob_get_queue_entry_count(&queue);
  ASSERT(count == 3);

  /* Test remove_queue */

  removed = iob_remove_queue(&queue);
  if (removed == NULL)
    {
      printf("ERROR: iob_remove_queue returned NULL\n");
      iob_free_queue(&queue);
      return -1;
    }

  printf("Removed from queue, iob=%p\n", removed);
  ASSERT(removed == iob1);
  iob_free_chain(removed);

  count = iob_get_queue_entry_count(&queue);
  printf("Queue entry count after removal: %u\n", count);
  ASSERT(count == 2);

  /* Remove second element */

  removed = iob_remove_queue(&queue);
  ASSERT(removed == iob2);
  iob_free_chain(removed);

  count = iob_get_queue_entry_count(&queue);
  ASSERT(count == 1);

  /* Remove last element */

  removed = iob_remove_queue(&queue);
  ASSERT(removed == iob3);
  iob_free_chain(removed);

  /* Queue should be empty now */

  ASSERT(IOB_QEMPTY(&queue));
  count = iob_get_queue_entry_count(&queue);
  printf("Queue is empty, entry count: %u\n", count);
  ASSERT(count == 0);

  printf("Test 3 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_chain_operations
 *
 * Description:
 *   Test IOB chain operations (concat, trimhead, trimtail)
 *
 ****************************************************************************/

static int test_iob_chain_operations(void)
{
  FAR struct iob_s *iob1;
  FAR struct iob_s *iob2;
  FAR struct iob_s *result;
  uint8_t data[64];
  uint8_t verify[128];
  int i;
  int chain_count;
  unsigned int pktlen;

  printf("\n=== Test 4: IOB Chain Operations ===\n");

  /* Allocate two IOBs */

  iob1 = iob_alloc(false);
  iob2 = iob_alloc(false);

  if (iob1 == NULL || iob2 == NULL)
    {
      printf("ERROR: Failed to allocate IOBs\n");
      if (iob1)
        {
          iob_free(iob1);
        }

      if (iob2)
        {
          iob_free(iob2);
        }

      return -1;
    }

  /* Fill with test data */

  for (i = 0; i < sizeof(data); i++)
    {
      data[i] = i;
    }

  iob_copyin(iob1, data, sizeof(data), 0, false);

  for (i = 0; i < sizeof(data); i++)
    {
      data[i] = i + 64;
    }

  iob_copyin(iob2, data, sizeof(data), 0, false);

  /* Test concat */

  printf("Concatenating chains...\n");
  pktlen = iob1->io_pktlen + iob2->io_pktlen;
  iob_concat(iob1, iob2);

  printf("After concat: io_pktlen=%u (expected %u)\n",
         iob1->io_pktlen, pktlen);
  ASSERT(iob1->io_pktlen == pktlen);

  chain_count = iob_count(iob1);
  printf("Chain count: %d\n", chain_count);

  /* Verify data after concat */

  iob_copyout(verify, iob1, sizeof(verify), 0);
  for (i = 0; i < 64; i++)
    {
      if (verify[i] != i)
        {
          printf("ERROR: Data mismatch at position %d\n", i);
          iob_free_chain(iob1);
          return -1;
        }
    }

  for (i = 64; i < 128; i++)
    {
      if (verify[i] != i)
        {
          printf("ERROR: Data mismatch at position %d\n", i);
          iob_free_chain(iob1);
          return -1;
        }
    }

  printf("Concat data integrity verified\n");

  /* Test trimhead */

  printf("Testing trimhead (remove 32 bytes)...\n");
  result = iob_trimhead(iob1, 32);
  ASSERT(result != NULL);
  printf("After trimhead: io_pktlen=%u\n", result->io_pktlen);
  ASSERT(result->io_pktlen == pktlen - 32);

  /* Test trimtail */

  printf("Testing trimtail (remove 32 bytes)...\n");
  result = iob_trimtail(result, 32);
  printf("After trimtail: io_pktlen=%u\n", result->io_pktlen);
  ASSERT(result->io_pktlen == pktlen - 64);

  /* Clean up */

  iob_free_chain(result);
  printf("Test 4 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_clone
 *
 * Description:
 *   Test IOB clone operations
 *
 ****************************************************************************/

static int test_iob_clone(void)
{
  FAR struct iob_s *iob1;
  FAR struct iob_s *iob2;
  uint8_t src_data[TEST_DATA_SIZE];
  uint8_t dest_data[TEST_DATA_SIZE];
  int i;
  int ret;

  printf("\n=== Test 5: IOB Clone ===\n");

  /* Prepare test data */

  for (i = 0; i < TEST_DATA_SIZE; i++)
    {
      src_data[i] = (i * 3) & 0xff;
    }

  /* Allocate source IOB */

  iob1 = iob_alloc(false);
  if (iob1 == NULL)
    {
      printf("ERROR: Failed to allocate source IOB\n");
      return -1;
    }

  ret = iob_copyin(iob1, src_data, TEST_DATA_SIZE, 0, false);
  if (ret < 0)
    {
      printf("ERROR: Failed to copy data to source IOB\n");
      iob_free_chain(iob1);
      return -1;
    }

  /* Allocate destination IOB */

  iob2 = iob_alloc(false);
  if (iob2 == NULL)
    {
      printf("ERROR: Failed to allocate destination IOB\n");
      iob_free_chain(iob1);
      return -1;
    }

  /* Test clone */

  printf("Cloning IOB...\n");
  ret = iob_clone(iob1, iob2, false, true);
  if (ret < 0)
    {
      printf("ERROR: iob_clone failed, ret=%d\n", ret);
      iob_free_chain(iob1);
      iob_free_chain(iob2);
      return -1;
    }

  printf("Clone success\n");
  printf("Original io_pktlen=%u, Clone io_pktlen=%u\n",
         iob1->io_pktlen, iob2->io_pktlen);
  ASSERT(iob1->io_pktlen == iob2->io_pktlen);

  /* Verify cloned data */

  memset(dest_data, 0, TEST_DATA_SIZE);
  ret = iob_copyout(dest_data, iob2, TEST_DATA_SIZE, 0);
  if (ret < 0)
    {
      printf("ERROR: Failed to copy out cloned data\n");
      iob_free_chain(iob1);
      iob_free_chain(iob2);
      return -1;
    }

  if (memcmp(src_data, dest_data, TEST_DATA_SIZE) != 0)
    {
      printf("ERROR: Cloned data mismatch\n");
      iob_free_chain(iob1);
      iob_free_chain(iob2);
      return -1;
    }

  printf("Cloned data integrity verified\n");

  /* Clean up */

  iob_free_chain(iob1);
  iob_free_chain(iob2);
  printf("Test 5 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_pack_contig
 *
 * Description:
 *   Test IOB pack and contig operations
 *
 ****************************************************************************/

static int test_iob_pack_contig(void)
{
  FAR struct iob_s *iob;
  uint8_t data[100];
  uint8_t verify[100];
  int i;
  int ret;

  printf("\n=== Test 6: IOB Pack and Contig ===\n");

  /* Allocate IOB */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      printf("ERROR: Failed to allocate IOB\n");
      return -1;
    }

  /* Add some data with offset */

  for (i = 0; i < sizeof(data); i++)
    {
      data[i] = i & 0xff;
    }

  ret = iob_copyin(iob, data, sizeof(data), 0, false);
  if (ret != sizeof(data))
    {
      printf("ERROR: iob_copyin failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  printf("Original io_pktlen=%u, io_offset=%u, io_len=%u\n",
         iob->io_pktlen, iob->io_offset, iob->io_len);

  /* Test pack - should consolidate data and remove offset */

  printf("Packing IOB...\n");
  iob = iob_pack(iob);
  if (iob == NULL)
    {
      printf("ERROR: iob_pack failed\n");
      return -1;
    }

  printf("After pack: io_pktlen=%u, io_offset=%u, io_len=%u\n",
         iob->io_pktlen, iob->io_offset, iob->io_len);

  /* Packing moves the data to the start of the buffers and keeps it */

  memset(verify, 0, sizeof(verify));
  if (iob->io_pktlen != sizeof(data) || iob->io_offset != 0 ||
      iob_copyout(verify, iob, sizeof(verify), 0) != sizeof(verify) ||
      memcmp(verify, data, sizeof(data)) != 0)
    {
      printf("ERROR: Wrong length, offset or data after iob_pack\n");
      iob_free_chain(iob);
      return -1;
    }

  /* Test contig - ensure contiguous space */

  printf("Testing contig (50 bytes)...\n");
  ret = iob_contig(iob, 50);
  if (ret < 0)
    {
      printf("ERROR: iob_contig failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  /* The first 50 bytes are now in the head IOB, with the data unchanged */

  memset(verify, 0, sizeof(verify));
  if (iob->io_len < 50 || iob->io_pktlen != sizeof(data) ||
      iob_copyout(verify, iob, sizeof(verify), 0) != sizeof(verify) ||
      memcmp(verify, data, sizeof(data)) != 0)
    {
      printf("ERROR: Wrong length or data after iob_contig\n");
      iob_free_chain(iob);
      return -1;
    }

  printf("Contig success\n");

  /* Test reserve: the headroom replaces the first 10 bytes of data */

  printf("Testing reserve (10 bytes headroom)...\n");
  iob_reserve(iob, 10);
  printf("After reserve: io_offset=%u, io_pktlen=%u\n",
         iob->io_offset, iob->io_pktlen);

  memset(verify, 0, sizeof(verify));
  if (iob->io_offset != 10 || iob->io_pktlen != sizeof(data) - 10 ||
      iob_copyout(verify, iob, sizeof(verify), 0) != sizeof(data) - 10 ||
      memcmp(verify, &data[10], sizeof(data) - 10) != 0)
    {
      printf("ERROR: Wrong offset, length or data after iob_reserve\n");
      iob_free_chain(iob);
      return -1;
    }

  /* Clean up */

  iob_free_chain(iob);
  printf("Test 6 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_update_pktlen
 *
 * Description:
 *   Test IOB packet length update
 *
 ****************************************************************************/

static int test_iob_update_pktlen(void)
{
  FAR struct iob_s *iob;
  uint8_t data[100];
  int i;
  int ret;

  printf("\n=== Test 7: IOB Update Packet Length ===\n");

  /* Allocate IOB */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      printf("ERROR: Failed to allocate IOB\n");
      return -1;
    }

  /* Add initial data */

  for (i = 0; i < sizeof(data); i++)
    {
      data[i] = i & 0xff;
    }

  iob_copyin(iob, data, sizeof(data), 0, false);
  printf("Initial io_pktlen=%u\n", iob->io_pktlen);

  /* Test expanding packet length */

  printf("Expanding packet length to 150 bytes...\n");
  ret = iob_update_pktlen(iob, 150, false);
  if (ret < 0)
    {
      printf("ERROR: iob_update_pktlen expand failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  printf("After expand: io_pktlen=%u\n", iob->io_pktlen);
  ASSERT(iob->io_pktlen == 150);

  /* Test shrinking packet length */

  printf("Shrinking packet length to 50 bytes...\n");
  ret = iob_update_pktlen(iob, 50, false);
  if (ret < 0)
    {
      printf("ERROR: iob_update_pktlen shrink failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  printf("After shrink: io_pktlen=%u\n", iob->io_pktlen);
  ASSERT(iob->io_pktlen == 50);

  /* Clean up */

  iob_free_chain(iob);
  printf("Test 7 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_queue_concat
 *
 * Description:
 *   Test IOB queue concatenation
 *
 ****************************************************************************/

static int test_iob_queue_concat(void)
{
  struct iob_queue_s queue1;
  struct iob_queue_s queue2;
  FAR struct iob_s *iob1;
  FAR struct iob_s *iob2;
  FAR struct iob_s *iob3;
  unsigned int count1;
  unsigned int count2;
  unsigned int total_count;

  printf("\n=== Test 8: IOB Queue Concatenation ===\n");

  /* Initialize queues */

  IOB_QINIT(&queue1);
  IOB_QINIT(&queue2);

  /* Allocate IOBs */

  iob1 = iob_alloc(false);
  iob2 = iob_alloc(false);
  iob3 = iob_alloc(false);

  if (iob1 == NULL || iob2 == NULL || iob3 == NULL)
    {
      printf("ERROR: Failed to allocate IOBs\n");
      if (iob1)
        {
          iob_free(iob1);
        }

      if (iob2)
        {
          iob_free(iob2);
        }

      if (iob3)
        {
          iob_free(iob3);
        }

      return -1;
    }

  /* Add to queues */

  iob_add_queue(iob1, &queue1);
  iob_add_queue(iob2, &queue1);
  count1 = iob_get_queue_entry_count(&queue1);
  printf("Queue1 entry count: %u\n", count1);
  ASSERT(count1 == 2);

  iob_add_queue(iob3, &queue2);
  count2 = iob_get_queue_entry_count(&queue2);
  printf("Queue2 entry count: %u\n", count2);
  ASSERT(count2 == 1);

  /* Test concat_queue */

  printf("Concatenating queue2 to queue1...\n");
  iob_concat_queue(&queue1, &queue2);

  total_count = iob_get_queue_entry_count(&queue1);
  printf("After concat, queue1 entry count: %u\n", total_count);
  ASSERT(total_count == 3);

  /* Queue2 should be empty */

  count2 = iob_get_queue_entry_count(&queue2);
  printf("After concat, queue2 entry count: %u\n", count2);
  ASSERT(count2 == 0);
  ASSERT(IOB_QEMPTY(&queue2));

  /* Clean up */

  iob_free_queue(&queue1);
  printf("Test 8 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_tailroom
 *
 * Description:
 *   Test IOB tailroom calculation
 *
 ****************************************************************************/

static int test_iob_tailroom(void)
{
  FAR struct iob_s *iob;
  uint8_t data[50];
  unsigned int tailroom;
  int i;

  printf("\n=== Test 9: IOB Tailroom ===\n");

  /* Allocate IOB */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      printf("ERROR: Failed to allocate IOB\n");
      return -1;
    }

  /* Check initial tailroom: all of the buffer after io_offset */

  tailroom = iob_tailroom(iob);
  printf("Initial tailroom: %u bytes\n", tailroom);
  if (tailroom != IOB_BUFSIZE(iob) - iob->io_offset)
    {
      printf("ERROR: Initial tailroom %u, expected %u\n",
             tailroom, IOB_BUFSIZE(iob) - iob->io_offset);
      iob_free_chain(iob);
      return -1;
    }

  /* Add some data */

  for (i = 0; i < sizeof(data); i++)
    {
      data[i] = i & 0xff;
    }

  if (iob_copyin(iob, data, sizeof(data), 0, false) != sizeof(data))
    {
      printf("ERROR: iob_copyin failed\n");
      iob_free_chain(iob);
      return -1;
    }

  /* Check tailroom after adding data */

  tailroom = iob_tailroom(iob);
  printf("Tailroom after adding %zu bytes: %u bytes\n",
         sizeof(data), tailroom);

  if (IOB_BUFSIZE(iob) >= sizeof(data) + iob->io_offset &&
      tailroom != IOB_BUFSIZE(iob) - iob->io_offset - sizeof(data))
    {
      printf("ERROR: Tailroom %u, expected %zu\n", tailroom,
             IOB_BUFSIZE(iob) - iob->io_offset - sizeof(data));
      iob_free_chain(iob);
      return -1;
    }

  /* Clean up */

  iob_free_chain(iob);
  printf("Test 9 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_pointer_flags
 *
 * Description:
 *   Test pointer low-bit flags implementation (the key feature of commit
 *   9a4364d3ce5b2fdd8ead81ffd8a913ae4f6b88a6)
 *
 ****************************************************************************/

static int test_iob_pointer_flags(void)
{
  struct iob_queue_s queue;
  FAR struct iob_s *chain1;
  FAR struct iob_s *chain2;
  FAR struct iob_s *chain3;
  FAR struct iob_s *chain4;
  FAR struct iob_s *removed;
  unsigned int count;
  unsigned int size;
  int navail;

  printf("\n=== Test 10: IOB Pointer Low-Bit Flags (Enhanced) ===\n");

  /* The chains below need POINTER_FLAGS_NIOBS free IOBs at the same time.
   * Smaller pools (sim:nsh has 8) cannot run this test, which is not a
   * failure of the IOB code.
   */

  navail = iob_navail(false);
  if (navail < POINTER_FLAGS_NIOBS)
    {
      printf("Test 10 SKIPPED: needs %d free IOBs, %d available\n",
             POINTER_FLAGS_NIOBS, navail);
      return 0;
    }

  printf("This test verifies the key feature of commit 9a4364d3ce5b2fd:\n");
  printf("Using pointer low-bit flags for queue management\n");
  printf("Testing with multi-IOB chains to fully validate the design\n\n");

  /* Initialize queue */

  IOB_QINIT(&queue);

  /* Create chains with different lengths:
   * Chain 1: 3 IOBs
   * Chain 2: 2 IOBs
   * Chain 3: 3 IOBs
   * Chain 4: 1 IOB
   * Total: 9 IOBs
   */

  printf("Creating IOB chains...\n");
  chain1 = create_iob_chain(3, 0xaa);
  if (chain1 == NULL)
    {
      printf("ERROR: Failed to create chain1\n");
      return -1;
    }

  chain2 = create_iob_chain(2, 0xbb);
  if (chain2 == NULL)
    {
      printf("ERROR: Failed to create chain2\n");
      iob_free_chain(chain1);
      return -1;
    }

  chain3 = create_iob_chain(3, 0xcc);
  if (chain3 == NULL)
    {
      printf("ERROR: Failed to create chain3\n");
      iob_free_chain(chain1);
      iob_free_chain(chain2);
      return -1;
    }

  chain4 = create_iob_chain(1, 0xdd);
  if (chain4 == NULL)
    {
      printf("ERROR: Failed to create chain4\n");
      iob_free_chain(chain1);
      iob_free_chain(chain2);
      iob_free_chain(chain3);
      return -1;
    }

  printf("Created 4 chains: 3, 2, 3, 1 IOBs each (total 9 IOBs)\n\n");

  /* Print initial chains before adding to queue */

  print_iob_chain(chain1, "Chain 1 (3 IOBs) - before queue");
  print_iob_chain(chain2, "Chain 2 (2 IOBs) - before queue");
  print_iob_chain(chain3, "Chain 3 (3 IOBs) - before queue");
  print_iob_chain(chain4, "Chain 4 (1 IOB) - before queue");

  /* Add chains to queue */

  printf("\n--- Adding chains to queue ---\n");

  iob_add_queue(chain1, &queue);

  printf("Added chain1 (3 IOBs) to queue\n");
  print_iob_queue(&queue, "Queue after adding chain1");

  iob_add_queue(chain2, &queue);

  printf("Added chain2 (2 IOBs) to queue\n");
  print_iob_queue(&queue, "Queue after adding chain2");

  iob_add_queue(chain3, &queue);

  printf("Added chain3 (3 IOBs) to queue\n");
  print_iob_queue(&queue, "Queue after adding chain3");

  iob_add_queue(chain4, &queue);

  printf("Added chain4 (1 IOB) to queue\n");
  print_iob_queue(&queue, "Queue after adding all 4 chains");

  /* Verify queue statistics */

  printf("\n--- Verifying queue statistics ---\n");
  count = iob_get_queue_entry_count(&queue);
  size = iob_get_queue_size(&queue);
  printf("Queue entry count: %u (expected 4)\n", count);
  printf("Queue size: %u bytes (expected %d)\n", size,
         POINTER_FLAGS_NBYTES);

  if (count != 4 || size != POINTER_FLAGS_NBYTES)
    {
      printf("ERROR: Wrong queue entry count or size\n");
      goto cleanup;
    }

  /* Remove chains one by one and verify */

  printf("\n--- Removing chains from queue ---\n");

  removed = iob_remove_queue(&queue);
  if (removed == NULL || removed != chain1)
    {
      printf("ERROR: Expected to remove chain1, got %p\n", removed);
      iob_free_chain(removed);
      goto cleanup;
    }

  printf("Removed chain1 (3 IOBs)\n");
  print_iob_queue(&queue, "Queue after removing chain1");
  iob_free_chain(removed);

  removed = iob_remove_queue(&queue);
  if (removed == NULL || removed != chain2)
    {
      printf("ERROR: Expected to remove chain2, got %p\n", removed);
      iob_free_chain(removed);
      goto cleanup;
    }

  printf("Removed chain2 (2 IOBs)\n");
  print_iob_queue(&queue, "Queue after removing chain2");
  iob_free_chain(removed);

  removed = iob_remove_queue(&queue);
  if (removed == NULL || removed != chain3)
    {
      printf("ERROR: Expected to remove chain3, got %p\n", removed);
      iob_free_chain(removed);
      goto cleanup;
    }

  printf("Removed chain3 (3 IOBs)\n");
  print_iob_queue(&queue, "Queue after removing chain3");
  iob_free_chain(removed);

  removed = iob_remove_queue(&queue);
  if (removed == NULL || removed != chain4)
    {
      printf("ERROR: Expected to remove chain4, got %p\n", removed);
      iob_free_chain(removed);
      goto cleanup;
    }

  printf("Removed chain4 (1 IOB)\n");
  print_iob_queue(&queue, "Queue after removing all chains");
  iob_free_chain(removed);

  /* Verify queue is empty */

  if (!IOB_QEMPTY(&queue))
    {
      printf("ERROR: Queue should be empty\n");
      return -1;
    }

  printf("\nQueue is empty\n");

  printf("\nTest 10 PASSED\n");
  return 0;

cleanup:
  iob_free_queue(&queue);
  return -1;
}

/****************************************************************************
 * Name: test_iob_thread
 *
 * Description:
 *   Original IOB test with copy/trim/pack/reserve and threading tests
 *
 ****************************************************************************/

static int test_iob_thread(void)
{
  int            ret;
  cpu_set_t      cpuset;
  pthread_attr_t attr;
  pthread_t      thread[2];

  struct iob_s *iob;
  int nbytes;
  int i;
  int navail;
  int chain_size;
  int chain_total;

  printf("\n=== Original IOB Test (copy/trim/pack/reserve) ===\n");

  iob = iob_alloc(false);

  /* Other tasks may hold part of the pool, so size the chain from what is
   * actually free: a blocking copy that asks for more can never complete.
   * Keep four buffers as headroom for transient allocations.
   */

  navail = iob_navail(false);
  if (navail <= 4)
    {
      printf("Only %d IOBs available\n", navail);
      iob_free(iob);
      return -1;
    }

  chain_size  = CONFIG_IOB_BUFSIZE * (navail - 4);
  chain_total = MAGIC_NUMBER1 + chain_size;

  for (i = 0; i < chain_size; i++)
    {
      g_buffer1[i] = (uint8_t)(i & 0xff);
    }

  memset(g_buffer2, 0xff, chain_size);

  iob_copyin(iob, g_buffer2, MAGIC_NUMBER1, 0, false);
  printf("Copy IN: MAGIC_NUMBER1, offset 0\n");
  ASSERT(iob->io_pktlen == MAGIC_NUMBER1);
  ASSERT(iob->io_offset == 0);
  ASSERT(iob->io_len == MAGIC_NUMBER1);

  iob_copyin(iob, g_buffer1, chain_size, MAGIC_NUMBER1, false);
  printf("Copy IN: %d bytes, offset 0\n", chain_size);
  ASSERT(iob->io_pktlen == chain_total);
  ASSERT(iob->io_offset == 0);
  ASSERT(iob->io_len == (CONFIG_IOB_BUFSIZE -iob->io_offset));

  nbytes = iob_copyout(g_buffer2, iob, chain_size, MAGIC_NUMBER1);
  printf("Copy OUT: %d, offset 0\n", nbytes);
  ASSERT(nbytes == chain_size);
  ASSERT(iob->io_pktlen == chain_total);
  ASSERT(iob->io_offset == 0);
  ASSERT(iob->io_len == (CONFIG_IOB_BUFSIZE -iob->io_offset));

  if (memcmp(g_buffer1, g_buffer2, nbytes) != 0)
    {
      printf("Buffer1 does not match g_buffer2\n");
      ASSERT(false);
    }

  iob = iob_trimhead(iob, MAGIC_NUMBER1);
  printf("Trim: MAGIC_NUMBER1 from the beginning of the list\n");
  ASSERT(iob->io_pktlen == (chain_total - MAGIC_NUMBER1));
  ASSERT(iob->io_offset == MAGIC_NUMBER1);
  ASSERT(iob->io_len == (CONFIG_IOB_BUFSIZE -iob->io_offset));

  iob = iob_trimtail(iob, MAGIC_NUMBER2);
  printf("Trim: MAGIC_NUMBER2 from the end of the list\n");
  ASSERT(iob->io_pktlen == (chain_total - MAGIC_NUMBER1 -
         MAGIC_NUMBER2));
  ASSERT(iob->io_offset == MAGIC_NUMBER1);
  ASSERT(iob->io_len == (CONFIG_IOB_BUFSIZE -iob->io_offset));

  nbytes = iob_copyout(g_buffer2, iob, chain_size, 0);
  printf("Copy OUT: %d, offset MAGIC_NUMBER1\n", nbytes);
  ASSERT(nbytes == iob->io_pktlen);
  ASSERT(iob->io_pktlen == (chain_total - MAGIC_NUMBER1 -
         MAGIC_NUMBER2));
  ASSERT(iob->io_offset == MAGIC_NUMBER1);
  ASSERT(iob->io_len == (CONFIG_IOB_BUFSIZE -iob->io_offset));

  if (memcmp(g_buffer1, g_buffer2, nbytes) != 0)
    {
      printf("Buffer1 does not match g_buffer2\n");
      ASSERT(false);
    }

  iob = iob_trimhead(iob, MAGIC_NUMBER2);
  printf("Trim: MAGIC_NUMBER2 from the beginning of the list\n");
  ASSERT(iob->io_pktlen == (chain_total - MAGIC_NUMBER1 -
         MAGIC_NUMBER2 - MAGIC_NUMBER2));

  nbytes = iob_copyout(g_buffer2, iob, chain_size, 0);
  printf("Copy OUT: %d, offset xxx\n", nbytes);
  ASSERT(nbytes == iob->io_pktlen);
  ASSERT(iob->io_pktlen == (chain_total - MAGIC_NUMBER1 -
         MAGIC_NUMBER2 - MAGIC_NUMBER2));

  if (memcmp(&g_buffer1[MAGIC_NUMBER2], g_buffer2, nbytes) != 0)
    {
      printf("Buffer1 does not match g_buffer2\n");
      ASSERT(false);
    }

  iob = iob_pack(iob);
  printf("Packed\n");
  ASSERT(iob->io_pktlen == (chain_total - MAGIC_NUMBER1 -
         MAGIC_NUMBER2 - MAGIC_NUMBER2));
  ASSERT(iob->io_offset == 0);

  nbytes = iob_copyout(g_buffer2, iob, chain_size, 0);
  printf("Copy OUT: %d, offset 0\n", nbytes);
  ASSERT(nbytes == iob->io_pktlen);
  ASSERT(iob->io_offset == 0);

  if (memcmp(&g_buffer1[MAGIC_NUMBER2], g_buffer2, nbytes) != 0)
    {
      printf("Buffer1 does not match g_buffer2\n");
      ASSERT(false);
    }

  nbytes = iob->io_pktlen;

  iob_reserve(iob, 55);
  printf("Reserve: adjust offset to 55\n");

  if (iob->io_offset != 55 || iob->io_pktlen + 55 != nbytes)
    {
      printf("Offset or packet length wrong\n");
      ASSERT(false);
    }

  iob_reserve(iob, 28);
  printf("Reserve: adjust offset to 28\n");

  if (iob->io_offset != 28 || iob->io_pktlen + 28 != nbytes)
    {
      printf("Offset or packet length wrong\n");
      ASSERT(false);
    }

  iob_free_chain(iob);

  /* test race condition between nothrottled and nothrottled */

  failed_count[0] = 0;
  failed_count[1] = 0;
  success_count[0] = 0;
  success_count[1] = 0;

  CPU_ZERO(&cpuset);
  CPU_SET(0, &cpuset);
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8192);
#ifdef CONFIG_SMP
  pthread_attr_setaffinity_np(&attr, sizeof(cpu_set_t), &cpuset);
#endif
  ret = pthread_create(&thread[0], &attr, thread_nothrottled, (void *)0);
  ASSERT(ret == 0);

  CPU_ZERO(&cpuset);
#if defined(CONFIG_SMP) && CONFIG_NCPUS > 1
  CPU_SET(1, &cpuset);
#endif
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8192);
#if defined(CONFIG_SMP) && CONFIG_NCPUS > 1
  pthread_attr_setaffinity_np(&attr, sizeof(cpu_set_t), &cpuset);
#endif
  ret = pthread_create(&thread[1], &attr, thread_nothrottled, (void *)1);
  ASSERT(ret == 0);

  pthread_join(thread[0], NULL);
  pthread_join(thread[1], NULL);
  printf("nothrottled thread 0 statistic failed_count %d success_count %d\n",
          failed_count[0], success_count[0]);
  printf("nothrottled thread 1 statistic failed_count %d success_count %d\n",
          failed_count[1], success_count[1]);

  /* test race condition between throttled and nothrottled */

  failed_count[0] = 0;
  failed_count[1] = 0;
  success_count[0] = 0;
  success_count[1] = 0;

  CPU_ZERO(&cpuset);
  CPU_SET(0, &cpuset);
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8192);
#ifdef CONFIG_SMP
  pthread_attr_setaffinity_np(&attr, sizeof(cpu_set_t), &cpuset);
#endif
  ret = pthread_create(&thread[0], &attr, thread_nothrottled, (void *)0);
  ASSERT(ret == 0);

  CPU_ZERO(&cpuset);
#if defined(CONFIG_SMP) && CONFIG_NCPUS > 1
  CPU_SET(1, &cpuset);
#endif
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8192);
#if defined(CONFIG_SMP) && CONFIG_NCPUS > 1
  pthread_attr_setaffinity_np(&attr, sizeof(cpu_set_t), &cpuset);
#endif
  ret = pthread_create(&thread[1], &attr, thread_throttled, (void *)1);
  ASSERT(ret == 0);

  pthread_join(thread[0], NULL);
  pthread_join(thread[1], NULL);
  printf("nothrottled thread 0 statistic failed_count %d success_count %d\n",
          failed_count[0], success_count[0]);
  printf("throttled thread 1 statistic failed_count %d success_count %d\n",
          failed_count[1], success_count[1]);

  /* test race condition between throttled and throttled */

  failed_count[0] = 0;
  failed_count[1] = 0;
  success_count[0] = 0;
  success_count[1] = 0;

  CPU_ZERO(&cpuset);
  CPU_SET(0, &cpuset);
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8192);
#ifdef CONFIG_SMP
  pthread_attr_setaffinity_np(&attr, sizeof(cpu_set_t), &cpuset);
#endif
  ret = pthread_create(&thread[0], &attr, thread_throttled, (void *)0);
  ASSERT(ret == 0);

  CPU_ZERO(&cpuset);
#if defined(CONFIG_SMP) && CONFIG_NCPUS > 1
  CPU_SET(1, &cpuset);
#endif
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8192);
#if defined(CONFIG_SMP) && CONFIG_NCPUS > 1
  pthread_attr_setaffinity_np(&attr, sizeof(cpu_set_t), &cpuset);
#endif
  ret = pthread_create(&thread[1], &attr, thread_throttled, (void *)1);
  ASSERT(ret == 0);

  pthread_join(thread[0], NULL);
  pthread_join(thread[1], NULL);
  printf("throttled thread 0 statistic failed_count %d success_count %d\n",
          failed_count[0], success_count[0]);
  printf("throttled thread 1 statistic failed_count %d success_count %d\n",
          failed_count[1], success_count[1]);
  if (success_count[0] + success_count[1] == 0)
    {
      printf("ERROR: no successful allocation in throttled test\n");
      return -1;
    }

  printf("Original IOB Test PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: count_chain_iobs
 *
 * Description:
 *   Count the number of IOBs belonging to a single chain, walking up to and
 *   including the IOB that carries the IOB_CHAIN_END flag.  A correct chain
 *   is always terminated by IOB_CHAIN_END; if the flag has been lost the
 *   walk falls back to the raw end of the singly linked list.
 *
 ****************************************************************************/

static int count_chain_iobs(FAR struct iob_s *chain)
{
  FAR struct iob_s *iob = chain;
  int count = 0;

  while (iob != NULL)
    {
      count++;

      if (IOB_FLAG_TEST(iob, IOB_CHAIN_END))
        {
          break;
        }

      iob = IOB_LINK_GET(iob);
    }

  return count;
}

/****************************************************************************
 * Name: extend_tail_case
 *
 * Description:
 *   One case of test_iob_queue_extend_tail(): enqueue chain1, extend it
 *   past one IOB with iob_copyin(), then link chain2 behind it, either with
 *   iob_add_queue() or by iob_concat_queue() of a second queue.
 *
 ****************************************************************************/

static int extend_tail_case(bool concat)
{
  struct iob_queue_s queue;
  struct iob_queue_s queue2;
  FAR struct iob_s *chain1;
  FAR struct iob_s *chain2;
  FAR struct iob_s *removed;
  unsigned int bufsize;
  unsigned int biglen;
  unsigned int chain1_pktlen;
  unsigned int chain2_pktlen;
  unsigned int i;
  int navail;
  int ret;

  printf("Linking chain2 with %s\n",
         concat ? "iob_concat_queue()" : "iob_add_queue()");

  navail = iob_navail(false);
  IOB_QINIT(&queue);
  IOB_QINIT(&queue2);

  /* chain1: a single IOB carrying a few bytes. */

  chain1 = iob_alloc(false);
  if (chain1 == NULL)
    {
      printf("ERROR: Failed to allocate chain1\n");
      return -1;
    }

  bufsize = IOB_BUFSIZE(chain1);

  iob_copyin(chain1, (FAR const uint8_t *)"hello", 5, 0, false);

  /* Enqueue chain1 while it is still a single IOB.  qh_tail now points at
   * this IOB and it carries the IOB_CHAIN_END flag.
   */

  iob_add_queue(chain1, &queue);
  ASSERT(iob_get_queue_entry_count(&queue) == 1);

  /* Extend chain1 past a single IOB's capacity so iob_copyin() must
   * allocate a second IOB, moving IOB_CHAIN_END to it and leaving qh_tail
   * stale.  Append after the existing "hello" (offset 5).
   */

  biglen = bufsize + (bufsize / 2) + 1;
  memset(g_buffer1, 0xa5, biglen);

  ret = iob_copyin(chain1, g_buffer1, biglen, 5, false);
  if (ret != (int)biglen)
    {
      printf("ERROR: iob_copyin extend failed, ret=%d\n", ret);
      iob_free_queue(&queue);
      return -1;
    }

  chain1_pktlen = chain1->io_pktlen;
  ASSERT(chain1_pktlen == 5 + biglen);

  /* chain1 must now span more than one IOB. */

  if (count_chain_iobs(chain1) < 2)
    {
      printf("ERROR: chain1 did not extend to a second IOB\n");
      iob_free_queue(&queue);
      return -1;
    }

  /* chain2: another independent single-IOB chain. */

  chain2 = iob_alloc(false);
  if (chain2 == NULL)
    {
      printf("ERROR: Failed to allocate chain2\n");
      iob_free_queue(&queue);
      return -1;
    }

  iob_copyin(chain2, (FAR const uint8_t *)"world", 5, 0, false);
  chain2_pktlen = chain2->io_pktlen;

  /* The operation that used to corrupt the extended tail chain. */

  if (concat)
    {
      iob_add_queue(chain2, &queue2);
      iob_concat_queue(&queue, &queue2);
      ASSERT(IOB_QEMPTY(&queue2));
    }
  else
    {
      iob_add_queue(chain2, &queue);
    }

  /* With the bug, linking chain2 overwrote the io_flink of chain1's head
   * and lost chain1's second IOB.  The entry count and the queue size
   * cannot show that: the head still carries IOB_CHAIN_END and the
   * io_pktlen of the whole chain.  What shows it is the content of
   * chain1 after the dequeue, and the lost IOB, which is never freed.
   */

  if (iob_get_queue_entry_count(&queue) != 2 ||
      iob_get_queue_size(&queue) != chain1_pktlen + chain2_pktlen)
    {
      printf("ERROR: queue has %u entries and %u bytes, expected 2 and "
             "%u\n", iob_get_queue_entry_count(&queue),
             iob_get_queue_size(&queue), chain1_pktlen + chain2_pktlen);
      iob_free_queue(&queue);
      return -1;
    }

  /* Dequeue the first chain and confirm it still contains all of its IOBs
   * and bytes: "hello" followed by the 0xa5 pattern.
   */

  removed = iob_remove_queue(&queue);
  if (removed != chain1 || count_chain_iobs(removed) < 2 ||
      removed->io_pktlen != chain1_pktlen)
    {
      printf("ERROR: chain1 corrupted after dequeue\n");
      iob_free_chain(removed);
      iob_free_queue(&queue);
      return -1;
    }

  memset(g_buffer2, 0, chain1_pktlen);
  ret = iob_copyout(g_buffer2, removed, chain1_pktlen, 0);
  if (ret != (int)chain1_pktlen || memcmp(g_buffer2, "hello", 5) != 0)
    {
      printf("ERROR: chain1 data lost, copied out %d of %u bytes\n",
             ret, chain1_pktlen);
      iob_free_chain(removed);
      iob_free_queue(&queue);
      return -1;
    }

  for (i = 5; i < chain1_pktlen; i++)
    {
      if (g_buffer2[i] != 0xa5)
        {
          printf("ERROR: chain1 data wrong at offset %u\n", i);
          iob_free_chain(removed);
          iob_free_queue(&queue);
          return -1;
        }
    }

  iob_free_chain(removed);

  removed = iob_remove_queue(&queue);
  if (removed != chain2 || removed->io_pktlen != chain2_pktlen)
    {
      printf("ERROR: chain2 corrupted after dequeue\n");
      iob_free_chain(removed);
      iob_free_queue(&queue);
      return -1;
    }

  iob_free_chain(removed);
  ASSERT(IOB_QEMPTY(&queue));

  /* Every IOB went back to the pool */

  if (iob_navail(false) != navail)
    {
      printf("ERROR: %d IOBs available after the test, %d before\n",
             iob_navail(false), navail);
      return -1;
    }

  return 0;
}

/****************************************************************************
 * Name: test_iob_queue_extend_tail
 *
 * Description:
 *   Regression test for 69c67a58493 ("mm/iob: fix stale qh_tail corrupting
 *   enqueued multi-IOB chains").
 *
 *   iob_add_queue()/iob_concat_queue() used to link a newly enqueued chain
 *   directly onto iobq->qh_tail.  But a chain may be extended (e.g. via
 *   iob_copyin(), as the UDP/TCP read-ahead buffering path does) AFTER it
 *   has been enqueued: iob_copyin() carries the IOB_CHAIN_END flag onto the
 *   freshly allocated last IOB while qh_tail still points at the original,
 *   now mid-chain, IOB.  Linking the next chain onto that stale tail
 *   overwrote the extended chain's internal io_flink, truncating it and
 *   planting a false chain boundary.
 *
 *   Reproduction sequence:
 *     1. Enqueue a small single-IOB chain (chain1).  qh_tail -> chain1.
 *     2. iob_copyin() enough data into chain1 to force allocation of a
 *        second IOB.  IOB_CHAIN_END moves to the new tail, but qh_tail is
 *        unchanged (still the original IOB).
 *     3. Link a second chain (chain2) behind it, with iob_add_queue() and,
 *        in a second case, with iob_concat_queue().
 *
 *   With the bug, step 3 overwrites chain1's internal link: chain1 is
 *   truncated to a single IOB, and its second IOB is lost.  After the fix
 *   chain1 comes out of the queue with all of its IOBs and data, and every
 *   IOB returns to the pool.
 *
 ****************************************************************************/

static int test_iob_queue_extend_tail(void)
{
  printf("\n=== Test 12: IOB Queue Extend Enqueued Tail Chain ===\n");

  if (extend_tail_case(false) < 0 || extend_tail_case(true) < 0)
    {
      return -1;
    }

  printf("Test 12 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: free_extra_iobs
 *
 * Description:
 *   Release the IOBs recorded by exhaust_iobs().
 *
 ****************************************************************************/

static void free_extra_iobs(int count)
{
  int i;

  for (i = 0; i < count; i++)
    {
      iob_free(g_extra[i]);
      g_extra[i] = NULL;
    }
}

/****************************************************************************
 * Name: exhaust_iobs
 *
 * Description:
 *   Take every remaining IOB from the pool and return how many were taken.
 *
 ****************************************************************************/

static int exhaust_iobs(void)
{
  int count = 0;

  while (count < IOB_TEST_NBUFFERS)
    {
      g_extra[count] = iob_tryalloc(false);
      if (g_extra[count] == NULL)
        {
          break;
        }

      count++;
    }

  return count;
}

/****************************************************************************
 * Name: test_iob_dump
 *
 * Description:
 *   Exercise iob_dump(), iob_dump_all(), iob_foreach() and iob_pool_info().
 *
 ****************************************************************************/

#ifdef CONFIG_DEBUG_FEATURES
static int test_iob_dump(void)
{
  FAR struct iob_s *iob;
  FAR struct mempoolinfo_s minfo;
  uint8_t data[64];
  int nextra = 0;
  int i;

  printf("\n=== Test 13: IOB Dump, Foreach and Pool Info ===\n");

  /* Empty-pool dump covers the total == 0 branch. */

  iob_dump_all("coverage: empty pool");

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      printf("ERROR: Failed to allocate IOB\n");
      return -1;
    }

  for (i = 0; i < sizeof(data); i++)
    {
      data[i] = (i & 1) ? (uint8_t)(i + 0x20) : (uint8_t)i;
    }

  if (iob_copyin(iob, data, sizeof(data), 0, false) != (int)sizeof(data))
    {
      printf("ERROR: iob_copyin failed\n");
      iob_free_chain(iob);
      return -1;
    }

  /* Normal dump, clipped length, partial line, and offset error. */

  iob_dump("coverage: normal", iob, sizeof(data), 0);
  iob_dump("coverage: clipped", iob, IOB_TEST_BUFSIZE, 1);
  iob_dump("coverage: partial", iob, sizeof(data) - 1, 1);
  iob_dump("coverage: bad offset", iob, sizeof(data),
           iob->io_pktlen + 1);

  if (iob_pool_info(0, &minfo) < 0)
    {
      printf("ERROR: iob_pool_info(0) failed\n");
      iob_free_chain(iob);
      return -1;
    }

  if (iob_pool_info(-1, &minfo) != -EINVAL ||
      iob_pool_info(CONFIG_IOB_NPOOLS, &minfo) != -EINVAL)
    {
      printf("ERROR: iob_pool_info invalid index did not fail\n");
      iob_free_chain(iob);
      return -1;
    }

  /* Put more IOBs in use than the dump cap so the truncation branch runs. */

  for (i = 0; i < CONFIG_IOB_DUMP_MAX_ENTRIES + 2; i++)
    {
      if (nextra >= IOB_TEST_NBUFFERS)
        {
          break;
        }

      g_extra[nextra] = iob_tryalloc(false);
      if (g_extra[nextra] == NULL)
        {
          break;
        }

      nextra++;
    }

  iob_dump_all("coverage: many active iobs");

  free_extra_iobs(nextra);
  iob_free_chain(iob);
  printf("Test 13 PASSED\n");
  return 0;
}

#endif

/****************************************************************************
 * Name: test_iob_queue_head_qentry
 *
 * Description:
 *   Exercise iob_add_queue_head(), iob_free_queue_qentry(),
 *   iob_concat_queue(), iob_peek_tail() and iob_next_queue_entry().
 *
 ****************************************************************************/

static int test_iob_queue_head_qentry(void)
{
  struct iob_queue_s queue;
  struct iob_queue_s queue2;
  FAR struct iob_s *c1;
  FAR struct iob_s *c2;
  FAR struct iob_s *c3;
  FAR struct iob_s *c4;
  FAR struct iob_s *c5;
  FAR struct iob_s *c6;

  printf("\n=== Test 14: Queue Head, Qentry and Tail Helpers ===\n");

  /* add_queue_head: empty queue, then non-empty queue. */

  IOB_QINIT(&queue);
  c1 = create_iob_chain(2, 0x11);
  c2 = create_iob_chain(2, 0x22);
  if (c1 == NULL || c2 == NULL)
    {
      printf("ERROR: Failed to create chains\n");
      if (c1)
        {
          iob_free_chain(c1);
        }

      if (c2)
        {
          iob_free_chain(c2);
        }

      return -1;
    }

  iob_add_queue_head(c1, &queue);
  ASSERT(queue.qh_head == c1);
  ASSERT(queue.qh_tail == IOB_LINK_GET(c1));

  iob_add_queue_head(c2, &queue);
  ASSERT(queue.qh_head == c2);
  ASSERT(iob_next_queue_entry(c2) == c1);
  ASSERT(iob_peek_tail(&queue) == IOB_LINK_GET(c1));
  iob_free_queue(&queue);

  /* free_queue_qentry: tail, middle and head removal. */

  IOB_QINIT(&queue);
  c1 = create_iob_chain(2, 0x11);
  c2 = create_iob_chain(2, 0x22);
  c3 = create_iob_chain(1, 0x33);
  if (c1 == NULL || c2 == NULL || c3 == NULL)
    {
      printf("ERROR: Failed to create chains\n");
      if (c1)
        {
          iob_free_chain(c1);
        }

      if (c2)
        {
          iob_free_chain(c2);
        }

      if (c3)
        {
          iob_free_chain(c3);
        }

      return -1;
    }

  iob_add_queue(c1, &queue);
  iob_add_queue(c2, &queue);
  iob_add_queue(c3, &queue);
  ASSERT(iob_get_queue_entry_count(&queue) == 3);

  iob_free_queue_qentry(c3, &queue);
  ASSERT(iob_get_queue_entry_count(&queue) == 2);
  ASSERT(iob_peek_tail(&queue) == IOB_LINK_GET(c2));

  iob_free_queue_qentry(c2, &queue);
  ASSERT(iob_get_queue_entry_count(&queue) == 1);
  ASSERT(iob_peek_queue(&queue) == c1);

  iob_free_queue_qentry(c1, &queue);
  ASSERT(IOB_QEMPTY(&queue));

  /* concat_queue: empty destination, then non-empty destination. */

  IOB_QINIT(&queue);
  IOB_QINIT(&queue2);
  c4 = create_iob_chain(2, 0x44);
  c5 = create_iob_chain(1, 0x55);
  c6 = create_iob_chain(1, 0x66);
  if (c4 == NULL || c5 == NULL || c6 == NULL)
    {
      printf("ERROR: Failed to create chains\n");
      if (c4)
        {
          iob_free_chain(c4);
        }

      if (c5)
        {
          iob_free_chain(c5);
        }

      if (c6)
        {
          iob_free_chain(c6);
        }

      return -1;
    }

  iob_add_queue(c4, &queue2);
  iob_concat_queue(&queue, &queue2);
  ASSERT(iob_get_queue_entry_count(&queue) == 1);
  ASSERT(IOB_QEMPTY(&queue2));

  iob_add_queue(c5, &queue2);
  iob_add_queue(c6, &queue2);
  iob_concat_queue(&queue, &queue2);
  ASSERT(iob_get_queue_entry_count(&queue) == 3);
  ASSERT(IOB_QEMPTY(&queue2));

  iob_free_queue(&queue);
  printf("Test 14 PASSED\n");
  return 0;
}

/****************************************************************************
 * Name: test_iob_edge_paths
 *
 * Description:
 *   Exercise the remaining error and multi-buffer paths of the IOB API.
 *
 ****************************************************************************/

static int test_iob_edge_paths(void)
{
  FAR struct iob_s *iob;
  FAR struct iob_s *iob2;
  FAR struct iob_s *head;
  uint8_t data[256];
  unsigned int bufsize;
  int ret;
  int n;

  printf("\n=== Test 15: IOB API Edge Paths ===\n");

  memset(g_buffer1, 0x5a, IOB_TEST_BUFFER_SIZE);
  memset(data, 0x5a, sizeof(data));

  /* Invalid sizes and the NULL packet. */

  if (iob_alloc_with_size(CONFIG_IOB_BUFSIZE + 1, false) != NULL)
    {
      printf("ERROR: iob_alloc_with_size accepted oversize\n");
      return -1;
    }

  if (iob_navail_with_size(CONFIG_IOB_BUFSIZE + 1, false) != -EINVAL)
    {
      printf("ERROR: iob_navail_with_size accepted oversize\n");
      return -1;
    }

  if (iob_update_pktlen(NULL, 16, false) != -EINVAL)
    {
      printf("ERROR: iob_update_pktlen(NULL) did not fail\n");
      return -1;
    }

  /* copy-in/copyout offset errors. */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      printf("ERROR: Failed to allocate IOB\n");
      return -1;
    }

  iob_copyin(iob, data, 16, 0, false);

  if (iob_copyin(iob, data, 16, (int)iob->io_pktlen + 1, false) !=
      -ESPIPE)
    {
      printf("ERROR: copy-in past end did not fail\n");
      iob_free_chain(iob);
      return -1;
    }

  if (iob_copyin(iob, data, 16, -(int)iob->io_offset - 1, false) !=
      -ESPIPE)
    {
      printf("ERROR: copy-in negative offset did not fail\n");
      iob_free_chain(iob);
      return -1;
    }

  if (iob_copyout(data, iob, 16, -(int)iob->io_offset - 1) != -ESPIPE)
    {
      printf("ERROR: copyout negative offset did not fail\n");
      iob_free_chain(iob);
      return -1;
    }

  if (iob_copyout(data, iob, 16, (int)iob->io_pktlen + 16) != 0)
    {
      printf("ERROR: copyout past end did not return 0\n");
      iob_free_chain(iob);
      return -1;
    }

  iob_free_chain(iob);

  /* Multi-buffer copy-in that clips at a mid-chain buffer. */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      printf("ERROR: Failed to allocate IOB\n");
      return -1;
    }

  bufsize = IOB_BUFSIZE(iob);
  ret = iob_copyin(iob, g_buffer1, bufsize + 16, 0, false);
  if (ret != (int)(bufsize + 16))
    {
      printf("ERROR: multi-buffer copy-in failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  ret = iob_copyin(iob, g_buffer1, bufsize + 64, 0, false);
  if (ret != (int)(bufsize + 64))
    {
      printf("ERROR: mid-chain copy-in failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  iob_free_chain(iob);

  /* update_pktlen: grow, then shrink. */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      return -1;
    }

  iob_copyin(iob, data, 16, 0, false);
  ret = iob_update_pktlen(iob, bufsize + 16, false);
  if (ret != (int)(bufsize + 16))
    {
      printf("ERROR: update_pktlen grow failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  ret = iob_update_pktlen(iob, 16, false);
  if (ret != 16)
    {
      printf("ERROR: update_pktlen shrink failed, ret=%d\n", ret);
      iob_free_chain(iob);
      return -1;
    }

  iob_free_chain(iob);

  /* update_pktlen grow shortfall when the pool is exhausted. */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      return -1;
    }

  iob_copyin(iob, data, 16, 0, false);
  n = exhaust_iobs();
  ret = iob_update_pktlen(iob, bufsize * 2, false);
  if (ret <= 0)
    {
      printf("ERROR: update_pktlen shortfall failed, ret=%d\n", ret);
      free_extra_iobs(n);
      iob_free_chain(iob);
      return -1;
    }

  free_extra_iobs(n);
  iob_free_chain(iob);

  /* trimtail: free the last buffer, then the whole chain. */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      return -1;
    }

  iob_copyin(iob, g_buffer1, bufsize + 16, 0, false);
  iob = iob_trimtail(iob, 16);
  if (iob == NULL || iob->io_pktlen != bufsize)
    {
      printf("ERROR: trimtail last buffer failed\n");
      if (iob)
        {
          iob_free_chain(iob);
        }

      return -1;
    }

  iob = iob_trimtail(iob, bufsize);
  if (iob != NULL)
    {
      printf("ERROR: trimtail full chain did not return NULL\n");
      iob_free_chain(iob);
      return -1;
    }

  /* trimhead: free the first buffer, then trim the rest to empty. */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      return -1;
    }

  iob_copyin(iob, g_buffer1, bufsize + 16, 0, false);
  iob = iob_trimhead(iob, bufsize);
  if (iob == NULL || iob->io_pktlen != 16)
    {
      printf("ERROR: trimhead first buffer failed\n");
      if (iob)
        {
          iob_free_chain(iob);
        }

      return -1;
    }

  iob = iob_trimhead(iob, iob->io_pktlen);
  if (iob == NULL || iob->io_pktlen != 0)
    {
      printf("ERROR: trimhead full chain failed\n");
      if (iob)
        {
          iob_free_chain(iob);
        }

      return -1;
    }

  iob_free_chain(iob);

  /* reserve beyond one buffer, single and multi buffer. */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      return -1;
    }

  iob_copyin(iob, data, 16, 0, false);
  iob_reserve(iob, CONFIG_IOB_BUFSIZE + 16);
  if (iob->io_pktlen != 0)
    {
      printf("ERROR: reserve over buffer left data\n");
      iob_free_chain(iob);
      return -1;
    }

  iob_free_chain(iob);

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      return -1;
    }

  iob_copyin(iob, g_buffer1, bufsize + 16, 0, false);
  iob_reserve(iob, bufsize + 8);
  iob_free_chain(iob);

  /* contig larger than the packet. */

  iob = iob_alloc(false);
  if (iob == NULL)
    {
      return -1;
    }

  iob_copyin(iob, data, 16, 0, false);
  if (iob_contig(iob, bufsize) != -ENOSPC)
    {
      printf("ERROR: contig accepted len > pktlen\n");
      iob_free_chain(iob);
      return -1;
    }

  iob_free_chain(iob);

  /* pack a chain whose head is empty. */

  iob = iob_alloc(false);
  iob2 = iob_alloc(false);
  if (iob == NULL || iob2 == NULL)
    {
      printf("ERROR: Failed to allocate IOBs\n");
      if (iob)
        {
          iob_free_chain(iob);
        }

      if (iob2)
        {
          iob_free_chain(iob2);
        }

      return -1;
    }

  iob_copyin(iob2, data, 16, 0, false);
  iob_concat(iob, iob2);
  head = iob_pack(iob);
  if (head == NULL || head->io_pktlen != 16)
    {
      printf("ERROR: pack with empty head failed\n");
      if (head)
        {
          iob_free_chain(head);
        }

      return -1;
    }

  iob_free_chain(head);

  /* clone_partial with offsets, then with a multi-buffer copy. */

  iob = iob_alloc(false);
  iob2 = iob_alloc(false);
  if (iob == NULL || iob2 == NULL)
    {
      printf("ERROR: Failed to allocate IOBs\n");
      if (iob)
        {
          iob_free_chain(iob);
        }

      if (iob2)
        {
          iob_free_chain(iob2);
        }

      return -1;
    }

  iob_copyin(iob, g_buffer1, bufsize + 64, 0, false);
  ret = iob_clone_partial(iob, 128, 16, iob2, 8, false, true);
  if (ret < 0 || iob2->io_pktlen != 136)
    {
      printf("ERROR: clone_partial offsets failed, ret=%d\n", ret);
      iob_free_chain(iob);
      iob_free_chain(iob2);
      return -1;
    }

  iob_free_chain(iob2);

  iob2 = iob_alloc(false);
  if (iob2 == NULL)
    {
      iob_free_chain(iob);
      return -1;
    }

  ret = iob_clone_partial(iob, bufsize + 64, 0, iob2, 0, false, true);
  if (ret < 0 || iob2->io_pktlen != bufsize + 64)
    {
      printf("ERROR: clone_partial multi-buffer failed, ret=%d\n", ret);
      iob_free_chain(iob);
      iob_free_chain(iob2);
      return -1;
    }

  iob_free_chain(iob);
  iob_free_chain(iob2);

  /* timedalloc timeout while the pool is empty. */

  n = exhaust_iobs();
  if (iob_timedalloc(false, 50) != NULL)
    {
      printf("ERROR: timedalloc returned a buffer from an empty pool\n");
      free_extra_iobs(n);
      return -1;
    }

  free_extra_iobs(n);

  printf("Test 15 PASSED\n");
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * iob_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int ret = 0;

  if (argc > 1)
    {
      unsigned long count = strtoul(argv[1], NULL, 0);

      if (strcmp(argv[1], "-q") == 0)
        {
          count = 200;
        }

      if (count > 0 && count <= TEST_COUNT)
        {
          g_test_count = (int)count;
        }
    }

  printf("==================================================\n");
  printf("IOB Comprehensive Test Suite\n");
  printf("==================================================\n");

  /* Run all API tests - stop on first failure */

  ret = test_iob_alloc_free();
  if (ret != 0)
    {
      printf("\n*** Test 1 (test_iob_alloc_free) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_copyin_copyout();
  if (ret != 0)
    {
      printf("\n*** Test 2 (test_iob_copyin_copyout) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_queue_operations();
  if (ret != 0)
    {
      printf("\n*** Test 3 (test_iob_queue_operations) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_chain_operations();
  if (ret != 0)
    {
      printf("\n*** Test 4 (test_iob_chain_operations) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_clone();
  if (ret != 0)
    {
      printf("\n*** Test 5 (test_iob_clone) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_pack_contig();
  if (ret != 0)
    {
      printf("\n*** Test 6 (test_iob_pack_contig) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_update_pktlen();
  if (ret != 0)
    {
      printf("\n*** Test 7 (test_iob_update_pktlen) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_queue_concat();
  if (ret != 0)
    {
      printf("\n*** Test 8 (test_iob_queue_concat) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_tailroom();
  if (ret != 0)
    {
      printf("\n*** Test 9 (test_iob_tailroom) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_pointer_flags();
  if (ret != 0)
    {
      printf("\n*** Test 10 (test_iob_pointer_flags) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_thread();
  if (ret != 0)
    {
      printf("\n*** Test 11 (test_iob_thread) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_queue_extend_tail();
  if (ret != 0)
    {
      printf("\n*** Test 12 (test_iob_queue_extend_tail) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

#ifdef CONFIG_DEBUG_FEATURES
  ret = test_iob_dump();
  if (ret != 0)
    {
      printf("\n*** Test 13 (test_iob_dump) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }
#endif

  ret = test_iob_queue_head_qentry();
  if (ret != 0)
    {
      printf("\n*** Test 14 (test_iob_queue_head_qentry) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_edge_paths();
  if (ret != 0)
    {
      printf("\n*** Test 15 (test_iob_edge_paths) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  ret = test_iob_refs();
  if (ret != 0)
    {
      printf("\n*** Test 16 (test_iob_refs) FAILED!"
             "Stopping execution. ***\n");
      goto test_failed;
    }

  /* All tests passed */

  printf("\n");
  printf("==================================================\n");
  printf("ALL IOB TESTS PASSED!\n");
  printf("==================================================\n");
  return 0;

test_failed:
  printf("==================================================\n");
  return ret;
}
