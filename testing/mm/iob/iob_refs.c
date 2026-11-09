/****************************************************************************
 * apps/testing/mm/iob/iob_refs.c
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

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/param.h>

#include <nuttx/mm/iob.h>

#include "iob_refs.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifdef CONFIG_BMP
#  define REF_BUFSIZE   CONFIG_IOB_BUFSIZE1_CPU0
#  define REF_NBUFFERS  CONFIG_IOB_NBUFFERS1_CPU0
#else
#  define REF_BUFSIZE   CONFIG_IOB_BUFSIZE
#  define REF_NBUFFERS  CONFIG_IOB_NBUFFERS
#endif

#if REF_BUFSIZE < 128
#  define REF_PAYLOAD   (REF_BUFSIZE / 2)
#else
#  define REF_PAYLOAD   64
#endif

#define REF_TRIM          8
#define REF_PATTERN_A     0xa5
#define REF_PATTERN_B     0x3c

#define REF_THREADS       4
#define REF_THREAD_LOOPS  256
#define REF_RACE_ROUNDS   128

/* How many holders, and how many queues, the fan-out cases build up.  Keep
 * it above two so that the step from "the first one" to "a later one" is
 * taken more than once.
 */

#define REF_FANOUT        4

#define REF_TIME_SEC      0x1234
#define REF_TIME_NSEC     0x5678

/* A queue is a holder like any other, and IOB_CHAIN_END on the chain's last
 * buffer is how the chain records that the holder taking its one link field
 * is that one.  The walk stops at the mark because the link past it belongs
 * to the chain behind this one.
 */

#define REF_IS_QUEUED(iob) ref_is_queued(iob)

/* atomic_read() yields a width that differs by target.  Narrow it once,
 * for printing and for comparing.
 */

#define REF_COUNT(iob) ((unsigned int)atomic_read(&(iob)->io_refs))

/* A tag only ever compared, never dereferenced. */

#define REF_CONN ((FAR struct socket_conn_s *)&g_ref_conn_tag)

#define REF_CHECK(cond, ...) \
  do \
    { \
      if (!(cond)) \
        { \
          printf("    ERROR: " __VA_ARGS__); \
          goto errout; \
        } \
    } \
  while (0)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct ref_case_s
{
  FAR const char *name;
  CODE int (*run)(void);
};

struct ref_thread_s
{
  FAR struct iob_s *iob;
  int loops;
  int ret;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static uint8_t g_ref_a[REF_PAYLOAD];
static uint8_t g_ref_b[REF_PAYLOAD];
/* Sized for a packet that fills two buffers exactly, which is what the
 * chain-boundary case needs.
 */

static uint8_t g_ref_chain[REF_BUFSIZE * 2];
static uint8_t g_ref_readback[REF_BUFSIZE + 64];
static int g_ref_conn_tag;

static FAR struct iob_s *g_ref_drained[REF_NBUFFERS];
static int g_ref_ndrained;

#if CONFIG_IOB_EXTRA_HEADS > 0
static FAR struct iob_s *g_ref_heads[CONFIG_IOB_EXTRA_HEADS];
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: ref_is_queued
 *
 * Description:
 *   Whether an iob_queue_s holds the chain starting at iob.
 *
 ****************************************************************************/

static bool ref_is_queued(FAR struct iob_s *iob)
{
  while (!IOB_FLAG_TEST(iob, IOB_CHAIN_END) && IOB_LINK_GET(iob) != NULL)
    {
      iob = IOB_LINK_GET(iob);
    }

  return IOB_FLAG_TEST(iob, IOB_CHAIN_END) != 0;
}

/****************************************************************************
 * Name: ref_alloc_filled
 *
 * Description:
 *   Allocate a single-buffer packet carrying a known pattern.
 *
 ****************************************************************************/

static FAR struct iob_s *ref_alloc_filled(FAR const uint8_t *pattern,
                                          unsigned int len)
{
  FAR struct iob_s *iob = iob_tryalloc(false);

  if (iob == NULL)
    {
      return NULL;
    }

  if (iob_copyin(iob, pattern, len, 0, false) != (int)len)
    {
      iob_free_chain(iob);
      return NULL;
    }

  return iob;
}

/****************************************************************************
 * Name: ref_payload_is
 *
 * Description:
 *   Whether the first len bytes of the packet still read back as pattern.
 *
 ****************************************************************************/

static bool ref_payload_is(FAR struct iob_s *iob,
                           FAR const uint8_t *pattern, unsigned int len)
{
  if (iob_copyout(g_ref_readback, iob, len, 0) != (int)len)
    {
      return false;
    }

  return memcmp(g_ref_readback, pattern, len) == 0;
}

/****************************************************************************
 * Name: ref_same_view
 *
 * Description:
 *   Whether two holders describe the packet identically.  Which of
 *   iob_ref()'s answers a holder was given must not show here.
 *
 ****************************************************************************/

static bool ref_same_view(FAR struct iob_s *a, FAR struct iob_s *b)
{
  return a->io_offset == b->io_offset && a->io_len == b->io_len &&
         a->io_pktlen == b->io_pktlen;
}

/****************************************************************************
 * Name: ref_drain_pool / ref_restore_pool
 *
 * Description:
 *   Take every buffer the pool will hand out, so that the paths which fall
 *   back to an allocation can be made to fail, and give them back.
 *
 ****************************************************************************/

static void ref_drain_pool(void)
{
  FAR struct iob_s *iob;

  while (g_ref_ndrained < (int)nitems(g_ref_drained))
    {
      iob = iob_tryalloc(false);
      if (iob == NULL)
        {
          break;
        }

      g_ref_drained[g_ref_ndrained++] = iob;
    }
}

static void ref_restore_pool(void)
{
  while (g_ref_ndrained > 0)
    {
      iob_free_chain(g_ref_drained[--g_ref_ndrained]);
    }
}

/****************************************************************************
 * Name: ref_pool_is_dry
 *
 * Description:
 *   Whether ref_drain_pool() got all of it.  A pool sized past the array is
 *   not a failure, only a case that cannot be run.
 *
 ****************************************************************************/

static bool ref_pool_is_dry(void)
{
  FAR struct iob_s *iob = iob_tryalloc(false);

  if (iob == NULL)
    {
      return true;
    }

  iob_free_chain(iob);
  return false;
}

/****************************************************************************
 * Name: ref_case_basic
 *
 * Description:
 *   The holder count itself: what a fresh buffer reports, what sharing adds
 *   to it, and when the buffer goes back to the pool.
 *
 ****************************************************************************/

static int ref_case_basic(void)
{
  FAR struct iob_s *iob;
  int navail;
  int held = 0;
  int ret = -1;

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  REF_CHECK(REF_COUNT(iob) == 1, "a fresh buffer has %u holders\n",
            REF_COUNT(iob));
  REF_CHECK(!IOB_IS_SHARED(iob), "a fresh buffer reports itself shared\n");

  /* iob_ref() hands back the buffer itself. */

  REF_CHECK(iob_ref(iob) == iob, "share did not return the buffer\n");
  held++;
  REF_CHECK(REF_COUNT(iob) == 2, "count is %u with two holders\n",
            REF_COUNT(iob));
  REF_CHECK(IOB_IS_SHARED(iob), "two holders do not report sharing\n");

  /* Nothing caps a packet at two holders, and iob_ref() hands out the
   * buffer as well while no queue has claimed its link field.
   */

  REF_CHECK(iob_ref(iob) == iob, "a third holder was refused\n");
  held++;
  REF_CHECK(iob_ref(iob) == iob, "ref did not reuse an unqueued buffer\n");
  held++;
  REF_CHECK(REF_COUNT(iob) == 4, "count is %u with four holders\n",
            REF_COUNT(iob));

  /* A holder that is not the last one returns nothing to the pool, and is
   * given no chain link: io_flink is not its own while others are there.
   */

  navail = iob_navail(false);
  held--;
  REF_CHECK(iob_free(iob) == NULL,
            "release by a non-last holder reported a link\n");
  REF_CHECK(REF_COUNT(iob) == 3, "count is %u with three holders\n",
            REF_COUNT(iob));
  REF_CHECK(iob_navail(false) == navail, "the buffer went back too early\n");

  iob_free_chain(iob);
  held--;
  REF_CHECK(REF_COUNT(iob) == 2, "count is %u with two holders\n",
            REF_COUNT(iob));

  iob_free_chain(iob);
  held--;
  REF_CHECK(REF_COUNT(iob) == 1, "count is %u with one holder\n",
            REF_COUNT(iob));
  REF_CHECK(!IOB_IS_SHARED(iob), "one holder still reports sharing\n");
  REF_CHECK(ref_payload_is(iob, g_ref_a, REF_PAYLOAD),
            "the payload did not survive the releases\n");
  REF_CHECK(iob_navail(false) == navail, "the buffer went back too early\n");

  /* The last one returns it. */

  iob_free_chain(iob);
  held = 0;
  REF_CHECK(iob_navail(false) == navail + 1,
            "the last release did not return the buffer\n");

  ret = 0;

errout:
  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  return ret;
}

/****************************************************************************
 * Name: ref_case_ref_chain
 *
 * Description:
 *   A reference on a chain head is a reference on the whole chain.  The
 *   first holder to enqueue it keeps it; the second needs metadata of its
 *   own, which no single head can provide for a chain, so it gets a copy.
 *
 ****************************************************************************/

static int ref_case_ref_chain(void)
{
  struct iob_queue_s q1;
  struct iob_queue_s q2;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *mine = NULL;
  FAR struct iob_s *deq;
  unsigned int len;
  unsigned int pktlen;
  int navail;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q1);
  IOB_QINIT(&q2);

  iob = iob_tryalloc(false);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;
  len = IOB_BUFSIZE(iob) + 16;
  REF_CHECK(len <= sizeof(g_ref_chain), "a buffer of %u bytes is too big\n",
            len);
  REF_CHECK(iob_copyin(iob, g_ref_chain, len, 0, false) == (int)len,
            "could not build a chained packet\n");
  REF_CHECK(IOB_LINK_GET(iob) != NULL,
            "the packet did not span a chain\n");
  pktlen = iob->io_pktlen;
  navail = iob_navail(false);

  mine = iob_ref(iob);
  held++;
  REF_CHECK(mine == iob, "ref did not hand out the chain\n");
  REF_CHECK(REF_COUNT(iob) == 2, "the chain has %u holders\n",
            REF_COUNT(iob));
  REF_CHECK(iob_navail(false) == navail, "holding a chain allocated %d\n",
            navail - iob_navail(false));

  iob_add_queue(iob, &q1);
  held--;
  iob_add_queue(mine, &q2);
  held--;
  mine = NULL;

  REF_CHECK(iob_peek_queue(&q1) == iob,
            "the first queue did not keep the chain\n");
  REF_CHECK(REF_COUNT(iob) == 1, "the first queue shares the chain\n");

  deq = iob_peek_queue(&q2);
  REF_CHECK(deq != NULL, "the second queue got nothing\n");
  REF_CHECK(deq != iob, "both queues took the same chain\n");
  REF_CHECK(deq->io_pktlen == pktlen, "the copy carries %u of %u bytes\n",
            deq->io_pktlen, pktlen);
  REF_CHECK(ref_payload_is(deq, g_ref_chain, REF_PAYLOAD),
            "the copy reads back differently\n");

  ret = 0;

errout:
  if (mine != NULL && mine != iob)
    {
      iob_free_chain(mine);
      held--;
    }

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q1);
  iob_free_queue(&q2);
  return ret;
}

/****************************************************************************
 * Name: ref_case_copy_queued_middle
 *
 * Description:
 *   Copying a shared chain that a queue holds ahead of another one must
 *   stop at this chain's own end.  The link on its last buffer points at
 *   the chain behind, which is no part of what is being copied.
 *
 ****************************************************************************/

static int ref_case_copy_queued_middle(void)
{
  struct iob_queue_s q1;
  struct iob_queue_s q2;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *behind = NULL;
  FAR struct iob_s *copy;
  unsigned int len;
  unsigned int pktlen;
  int nbufs;
  int navail;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q1);
  IOB_QINIT(&q2);

  iob = iob_tryalloc(false);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  /* A packet that fills its buffers exactly: the copy of it then ends on a
   * buffer boundary, where a walk that ran on into the chain behind asks
   * for one buffer more than the packet needs.
   */

  len = IOB_BUFSIZE(iob) * 2;
  REF_CHECK(len <= sizeof(g_ref_chain), "a buffer of %u bytes is too big\n",
            len);
  REF_CHECK(iob_copyin(iob, g_ref_chain, len, 0, false) == (int)len,
            "could not build a chained packet\n");
  REF_CHECK(IOB_LINK_GET(iob) != NULL, "the packet did not span a chain\n");
  pktlen = iob->io_pktlen;

  REF_CHECK(iob_ref(iob) == iob, "share failed\n");
  held++;

  /* The first holder takes the queue slot, and a chain behind it then takes
   * over the link on the shared chain's last buffer.
   */

  iob_add_queue(iob, &q1);
  held--;

  behind = ref_alloc_filled(g_ref_b, REF_PAYLOAD);
  REF_CHECK(behind != NULL, "allocation failed\n");
  iob_add_queue(behind, &q1);
  behind = NULL;

  REF_CHECK(iob_get_queue_entry_count(&q1) == 2,
            "the queue holds %u chains\n", iob_get_queue_entry_count(&q1));

  navail = iob_navail(false);

  /* The second holder cannot have the slot, so it is given a copy. */

  iob_add_queue(iob, &q2);
  held--;

  copy = iob_peek_queue(&q2);
  REF_CHECK(copy != NULL, "the second holder was not enqueued\n");
  REF_CHECK(copy != iob, "both queues took the same chain\n");
  REF_CHECK(copy->io_pktlen == pktlen, "the copy carries %u of %u bytes\n",
            copy->io_pktlen, pktlen);
  REF_CHECK(ref_payload_is(copy, g_ref_chain, REF_PAYLOAD),
            "the copy reads back differently\n");

  nbufs = navail - iob_navail(false);
  REF_CHECK(nbufs == 2, "the copy took %d buffers for %u bytes\n",
            nbufs, pktlen);

  REF_CHECK(iob_get_queue_entry_count(&q1) == 2,
            "the first queue now holds %u chains\n",
            iob_get_queue_entry_count(&q1));
  REF_CHECK(iob_get_queue_entry_count(&q2) == 1,
            "the second queue holds %u chains\n",
            iob_get_queue_entry_count(&q2));

  ret = 0;

errout:
  if (behind != NULL)
    {
      iob_free_chain(behind);
    }

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q1);
  iob_free_queue(&q2);
  return ret;
}

/****************************************************************************
 * Name: ref_case_free_queued_link
 *
 * Description:
 *   Releasing a shared buffer whose link field belongs to a queue must
 *   neither report nor rewrite the chain behind it.
 *
 ****************************************************************************/

static int ref_case_free_queued_link(void)
{
  struct iob_queue_s q;
  FAR struct iob_s *a = NULL;
  FAR struct iob_s *b = NULL;
  FAR struct iob_s *deq;
  unsigned int pktlen;
  int held_a = 0;
  int held_b = 0;
  int ret = -1;

  IOB_QINIT(&q);

  a = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  b = ref_alloc_filled(g_ref_b, REF_PAYLOAD);
  if (a == NULL || b == NULL)
    {
      printf("    ERROR: allocation failed\n");
      held_a = a != NULL ? 1 : 0;
      held_b = b != NULL ? 1 : 0;
      goto errout;
    }

  held_a = 1;
  held_b = 1;

  REF_CHECK(iob_ref(a) == a, "share failed\n");
  held_a++;

  /* Enqueueing transfers the caller's reference to the queue. */

  iob_add_queue(a, &q);
  held_a--;
  iob_add_queue(b, &q);
  held_b--;

  REF_CHECK(iob_get_queue_entry_count(&q) == 2,
            "the queue holds %u chains\n", iob_get_queue_entry_count(&q));
  REF_CHECK(REF_IS_QUEUED(a) && REF_IS_QUEUED(b),
            "a queued buffer is not marked as such\n");
  REF_CHECK(IOB_LINK_GET(a) == b, "the queue did not link the chains\n");
  REF_CHECK(REF_COUNT(a) == 2, "a has %u holders\n",
            REF_COUNT(a));

  pktlen = b->io_pktlen;

  held_a = 0;
  REF_CHECK(iob_free(a) == NULL,
            "release by a non-last holder reported the queue's link\n");

  REF_CHECK(b->io_pktlen == pktlen,
            "releasing a shared buffer rewrote the next chain\n");
  REF_CHECK(iob_get_queue_entry_count(&q) == 2,
            "the queue lost a chain\n");
  REF_CHECK(REF_COUNT(a) == 1, "a has %u holders after the release\n",
            REF_COUNT(a));

  /* Both chains come back out intact. */

  deq = iob_remove_queue(&q);
  REF_CHECK(deq == a, "the first chain out is not the first one in\n");
  REF_CHECK(!REF_IS_QUEUED(a), "dequeue left the buffer marked queued\n");
  REF_CHECK(ref_payload_is(a, g_ref_a, REF_PAYLOAD),
            "the first chain lost its payload\n");
  iob_free_chain(deq);

  deq = iob_remove_queue(&q);
  REF_CHECK(deq == b, "the second chain out is not the second one in\n");
  REF_CHECK(ref_payload_is(b, g_ref_b, REF_PAYLOAD),
            "the second chain lost its payload\n");
  iob_free_chain(deq);

  ret = 0;

errout:
  while (held_a-- > 0)
    {
      iob_free_chain(a);
    }

  while (held_b-- > 0)
    {
      iob_free_chain(b);
    }

  iob_free_queue(&q);
  return ret;
}

/****************************************************************************
 * Name: ref_case_release_chain
 *
 * Description:
 *   Every buffer of a chain counts the chain's holders, so a holder can
 *   release a shared chain buffer by buffer without taking what the others
 *   still reach, and without stepping past the chain's end into the chain
 *   a queue keeps behind it.
 *
 ****************************************************************************/

static int ref_case_release_chain(void)
{
  struct iob_queue_s q;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *behind = NULL;
  FAR struct iob_s *queued;
  FAR struct iob_s *tail;
  FAR struct iob_s *buf;
  FAR struct iob_s *deq;
  unsigned int len;
  int navail;
  int nbufs;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q);

  iob = iob_tryalloc(false);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;
  len = IOB_BUFSIZE(iob) + 16;
  REF_CHECK(len <= sizeof(g_ref_chain), "a buffer of %u bytes is too big\n",
            len);
  REF_CHECK(iob_copyin(iob, g_ref_chain, len, 0, false) == (int)len,
            "could not build a chained packet\n");
  tail = IOB_LINK_GET(iob);
  REF_CHECK(tail != NULL && IOB_LINK_GET(tail) == NULL,
            "the packet is not a two-buffer chain\n");

  REF_CHECK(iob_ref(iob) == iob, "share failed\n");
  held++;
  REF_CHECK(REF_COUNT(iob) == 2 && REF_COUNT(tail) == 2,
            "the chain counts %u and %u holders\n",
            REF_COUNT(iob), REF_COUNT(tail));

  navail = iob_navail(false);
  nbufs = 0;
  for (buf = iob; buf != NULL; buf = iob_free(buf))
    {
      nbufs++;
    }

  held--;
  REF_CHECK(nbufs == 2, "the release walked %d buffers\n", nbufs);
  REF_CHECK(iob_navail(false) == navail,
            "a non-last release returned %d buffers\n",
            iob_navail(false) - navail);
  REF_CHECK(REF_COUNT(iob) == 1 && REF_COUNT(tail) == 1,
            "the chain counts %u and %u holders after it\n",
            REF_COUNT(iob), REF_COUNT(tail));
  REF_CHECK(ref_payload_is(iob, g_ref_chain, len),
            "the remaining holder lost its payload\n");

  /* Queued ahead of another chain, the tail's link is the queue's. */

  iob_add_queue(iob, &q);
  held--;

  behind = ref_alloc_filled(g_ref_b, REF_PAYLOAD);
  REF_CHECK(behind != NULL, "allocation failed\n");
  queued = behind;
  iob_add_queue(behind, &q);
  behind = NULL;
  REF_CHECK(IOB_LINK_GET(tail) == queued,
            "the queue did not link the chains\n");

  REF_CHECK(iob_ref(iob) == iob, "share failed\n");
  held++;
  REF_CHECK(REF_COUNT(tail) == 2 && REF_COUNT(queued) == 1,
            "ref counted %u on the tail and %u on the chain behind\n",
            REF_COUNT(tail), REF_COUNT(queued));

  navail = iob_navail(false);
  iob_free_chain(iob);
  held--;
  REF_CHECK(iob_navail(false) == navail,
            "releasing a queued chain returned %d buffers\n",
            iob_navail(false) - navail);
  REF_CHECK(REF_COUNT(iob) == 1 && REF_COUNT(tail) == 1 &&
            REF_COUNT(queued) == 1,
            "counts are %u, %u and %u behind after the release\n",
            REF_COUNT(iob), REF_COUNT(tail), REF_COUNT(queued));
  REF_CHECK(iob_get_queue_entry_count(&q) == 2,
            "the queue holds %u chains\n", iob_get_queue_entry_count(&q));

  deq = iob_remove_queue(&q);
  REF_CHECK(deq == iob, "the first chain out is not the first one in\n");
  REF_CHECK(ref_payload_is(deq, g_ref_chain, len),
            "the first chain lost its payload\n");
  iob_free_chain(deq);

  deq = iob_remove_queue(&q);
  REF_CHECK(deq == queued,
            "the second chain out is not the second one in\n");
  REF_CHECK(ref_payload_is(deq, g_ref_b, REF_PAYLOAD),
            "the chain behind lost its payload\n");
  iob_free_chain(deq);

  ret = 0;

errout:
  if (behind != NULL)
    {
      iob_free_chain(behind);
    }

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q);
  return ret;
}

/****************************************************************************
 * Name: ref_case_ref_answers
 *
 * Description:
 *   iob_ref() reuses the buffer while its link field is free and gives the
 *   caller metadata of its own once a queue has taken it.
 *
 ****************************************************************************/

static int ref_case_ref_answers(void)
{
  struct iob_queue_s q;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *mine = NULL;
  FAR struct iob_s *deq;
  unsigned int offset;
  unsigned int len;
  unsigned int pktlen;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q);

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  REF_CHECK(iob_ref(iob) == iob, "ref did not reuse an unqueued buffer\n");
  held++;
  iob_free_chain(iob);
  held--;

  iob_add_queue(iob, &q);
  held--;
  REF_CHECK(REF_IS_QUEUED(iob), "the queue did not claim the buffer\n");

  mine = iob_ref(iob);
  held++;
  REF_CHECK(mine == iob, "ref did not hand out a queued buffer\n");

  /* Trimming takes a packet of its own: it must not move the queued
   * buffer's view of the packet, nor touch the bytes.
   */

  REF_CHECK(iob_unshare(&mine, true) == 0, "unshare failed\n");
  held--;
  REF_CHECK(mine != iob, "unshare left the metadata shared\n");
  REF_CHECK(!REF_IS_QUEUED(mine), "the new holder came back queued\n");
  REF_CHECK(REF_COUNT(mine) == 1, "the new holder shares its buffer\n");
  REF_CHECK(ref_same_view(mine, iob),
            "the new holder sees a different packet\n");
  REF_CHECK(ref_payload_is(mine, g_ref_a, REF_PAYLOAD),
            "the new holder reads back differently\n");

  offset = iob->io_offset;
  len = iob->io_len;
  pktlen = iob->io_pktlen;

  mine = iob_trimhead(mine, REF_TRIM);
  REF_CHECK(mine != NULL, "trimhead consumed the packet\n");
  REF_CHECK(mine->io_pktlen == pktlen - REF_TRIM,
            "trim left %u of %u bytes\n", mine->io_pktlen, pktlen);
  REF_CHECK(iob->io_offset == offset && iob->io_len == len &&
            iob->io_pktlen == pktlen,
            "trimming one holder moved another's view\n");
  REF_CHECK(ref_payload_is(iob, g_ref_a, REF_PAYLOAD),
            "trimming rewrote the payload\n");

  iob_free_chain(mine);
  mine = NULL;

  deq = iob_remove_queue(&q);
  REF_CHECK(deq == iob, "the queue gave back another buffer\n");
  iob_free_chain(deq);

  ret = 0;

errout:
  if (mine != NULL && mine != iob)
    {
      iob_free_chain(mine);
    }

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q);
  return ret;
}

/****************************************************************************
 * Name: ref_case_ref_metadata
 *
 * Description:
 *   Per-holder metadata comes along on every answer iob_ref() can give, so
 *   that a holder cannot tell which one it got.
 *
 ****************************************************************************/

static int ref_case_ref_metadata(void)
{
  struct iob_queue_s q;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *mine = NULL;
  FAR struct iob_s *deq;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q);

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  iob->io_conn = REF_CONN;
#ifdef CONFIG_NET_TIMESTAMP
  iob->io_time.tv_sec = REF_TIME_SEC;
  iob->io_time.tv_nsec = REF_TIME_NSEC;
#endif
  IOB_SET_OWNER(iob, "iob refs test");

  iob_add_queue(iob, &q);
  held--;

  mine = iob_ref(iob);
  held++;
  REF_CHECK(iob_unshare(&mine, false) == 0, "unshare failed\n");
  held--;
  REF_CHECK(mine != iob, "unshare left the metadata shared\n");
  REF_CHECK(mine->io_conn == REF_CONN, "io_conn was not carried over\n");
#ifdef CONFIG_NET_TIMESTAMP
  REF_CHECK(mine->io_time.tv_sec == REF_TIME_SEC &&
            mine->io_time.tv_nsec == REF_TIME_NSEC,
            "io_time was not carried over\n");
#endif
#ifdef CONFIG_DEBUG_IOB
  REF_CHECK(strcmp(IOB_GET_OWNER(mine), IOB_GET_OWNER(iob)) == 0,
            "the owner tag was not carried over\n");
#endif

  iob_free_chain(mine);
  mine = NULL;

  deq = iob_remove_queue(&q);
  iob_free_chain(deq);

  ret = 0;

errout:
  if (mine != NULL && mine != iob)
    {
      iob_free_chain(mine);
    }

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q);
  return ret;
}

/****************************************************************************
 * Name: ref_case_unshare
 *
 * Description:
 *   A buffer with other holders needs a packet of its own before trimming,
 *   and so does a head over a payload someone else still holds.
 *
 ****************************************************************************/

static int ref_case_unshare(void)
{
  struct iob_queue_s q;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *mine = NULL;
  FAR struct iob_s *probe;
  FAR struct iob_s *deq;
  unsigned int offset;
  unsigned int len;
  unsigned int pktlen;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q);

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  /* A sole holder already owns its metadata. */

  probe = iob;
  REF_CHECK(iob_unshare(&probe, false) == 0, "unshare failed\n");
  REF_CHECK(probe == iob, "unshare replaced a private buffer\n");

  /* Two holders: the caller is given a packet of its own in exchange for
   * the reference it held.
   */

  REF_CHECK(iob_ref(iob) == iob, "share failed\n");
  held++;

  mine = iob;
  REF_CHECK(iob_unshare(&mine, true) == 0, "unshare failed\n");
  REF_CHECK(mine != iob, "unshare left the metadata shared\n");
  held--;

  REF_CHECK(REF_COUNT(mine) == 1, "the new metadata is shared\n");
  REF_CHECK(ref_same_view(mine, iob),
            "the new holder sees a different packet\n");

  offset = iob->io_offset;
  len = iob->io_len;
  pktlen = iob->io_pktlen;

  mine = iob_trimhead(mine, REF_TRIM);
  REF_CHECK(mine != NULL, "trimhead consumed the packet\n");
  REF_CHECK(iob->io_offset == offset && iob->io_len == len &&
            iob->io_pktlen == pktlen,
            "trimming the new holder moved the other's view\n");
  REF_CHECK(ref_payload_is(iob, g_ref_a, REF_PAYLOAD),
            "trimming rewrote the payload\n");

  iob_free_chain(mine);
  mine = NULL;

  /* A queue holding the chain does not stop a reader from sharing it: the
   * reader never touches io_flink.  One that later enqueues is given
   * metadata of its own, and one that trims a packet of its own.
   */

  iob_add_queue(iob, &q);
  held--;

  mine = iob_ref(iob);
  held++;
  REF_CHECK(mine == iob, "ref did not hand out a queued buffer\n");

  /* iob_unshare() trades that reference for metadata of the caller's own,
   * so the queued buffer is left with the queue's reference alone.
   */

  REF_CHECK(iob_unshare(&mine, false) == 0, "unshare failed\n");
  held--;
  REF_CHECK(mine != iob, "unshare left a queued buffer shared\n");

  /* A head is enough to queue, not to trim: while the queued buffer still
   * holds the bytes, trimming asks for a packet of its own.
   */

  REF_CHECK(iob_unshare(&mine, true) == 0, "unshare failed\n");
  REF_CHECK(IOB_DATA(mine) != IOB_DATA(iob),
            "a head over held bytes was kept for trimming\n");

  offset = iob->io_offset;
  len = iob->io_len;
  pktlen = iob->io_pktlen;

  mine = iob_trimhead(mine, REF_TRIM);
  REF_CHECK(mine != NULL, "trimhead consumed the packet\n");
  REF_CHECK(iob->io_offset == offset && iob->io_len == len &&
            iob->io_pktlen == pktlen,
            "trimming moved the queued buffer's view\n");

  iob_free_chain(mine);
  mine = NULL;

  deq = iob_remove_queue(&q);
  iob_free_chain(deq);

  ret = 0;

errout:
  if (mine != NULL && mine != iob)
    {
      iob_free_chain(mine);
    }

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q);
  return ret;
}

/****************************************************************************
 * Name: ref_case_queue_claim
 *
 * Description:
 *   A buffer belongs to at most one queue.  The first holder to enqueue
 *   keeps it and a later one is given a chain of its own, so that neither
 *   caller has to know the buffer was shared.
 *
 ****************************************************************************/

static int ref_case_queue_claim(void)
{
  struct iob_queue_s q1;
  struct iob_queue_s q2;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *second;
  FAR struct iob_s *deq;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q1);
  IOB_QINIT(&q2);

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;
  REF_CHECK(iob_ref(iob) == iob, "share failed\n");
  held++;

  iob_add_queue(iob, &q1);
  held--;
  REF_CHECK(iob_peek_queue(&q1) == iob,
            "the first holder did not enqueue the buffer\n");
  REF_CHECK(REF_IS_QUEUED(iob), "the queue did not claim the buffer\n");

  iob_add_queue(iob, &q2);
  held--;
  second = iob_peek_queue(&q2);
  REF_CHECK(second != NULL, "the second holder was not enqueued\n");
  REF_CHECK(second != iob, "the same buffer went into two queues\n");
  REF_CHECK(REF_IS_QUEUED(second),
            "the second entry is not marked queued\n");
  REF_CHECK(ref_payload_is(second, g_ref_a, REF_PAYLOAD),
            "the second entry reads back differently\n");
  REF_CHECK(iob_get_queue_entry_count(&q1) == 1 &&
            iob_get_queue_entry_count(&q2) == 1,
            "the queues hold %u and %u chains\n",
            iob_get_queue_entry_count(&q1),
            iob_get_queue_entry_count(&q2));

  deq = iob_remove_queue(&q2);
  REF_CHECK(deq == second, "the second queue gave back another buffer\n");
  iob_free_chain(deq);

  deq = iob_remove_queue(&q1);
  REF_CHECK(deq == iob, "the first queue gave back another buffer\n");
  REF_CHECK(ref_payload_is(iob, g_ref_a, REF_PAYLOAD),
            "the first entry lost its payload\n");
  iob_free_chain(deq);
  held = 0;

  /* iob_add_queue_head() claims the slot the same way. */

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  REF_CHECK(iob != NULL, "allocation failed\n");
  held = 1;
  REF_CHECK(iob_ref(iob) == iob, "share failed\n");
  held++;

  iob_add_queue_head(iob, &q1);
  held--;
  iob_add_queue_head(iob, &q2);
  held--;

  second = iob_peek_queue(&q2);
  REF_CHECK(iob_peek_queue(&q1) == iob,
            "the first holder did not enqueue the buffer\n");
  REF_CHECK(second != NULL, "the second holder was not enqueued\n");
  REF_CHECK(second != iob, "the same buffer went into two queues\n");
  REF_CHECK(ref_payload_is(second, g_ref_a, REF_PAYLOAD),
            "the second entry reads back differently\n");

  deq = iob_remove_queue(&q2);
  iob_free_chain(deq);
  deq = iob_remove_queue(&q1);
  iob_free_chain(deq);
  held = 0;

  ret = 0;

errout:
  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q1);
  iob_free_queue(&q2);
  return ret;
}

/****************************************************************************
 * Name: ref_check_fanout
 *
 * Description:
 *   Called while every queue holds its chain at once: one chain each, no
 *   two of them the same object, and all of them describing the one packet.
 *
 ****************************************************************************/

static int ref_check_fanout(FAR struct iob_queue_s *queues,
                            FAR struct iob_s **entries, int n)
{
  int i;
  int j;

  for (i = 0; i < n; i++)
    {
      if (entries[i] == NULL)
        {
          printf("    ERROR: queue %d holds nothing\n", i);
          return -1;
        }

      if (iob_get_queue_entry_count(&queues[i]) != 1)
        {
          printf("    ERROR: queue %d holds %u chains\n", i,
                 iob_get_queue_entry_count(&queues[i]));
          return -1;
        }

      if (!REF_IS_QUEUED(entries[i]))
        {
          printf("    ERROR: entry %d is not marked queued\n", i);
          return -1;
        }

      if (!ref_payload_is(entries[i], g_ref_a, REF_PAYLOAD))
        {
          printf("    ERROR: entry %d reads back differently\n", i);
          return -1;
        }

      if (!ref_same_view(entries[i], entries[0]))
        {
          printf("    ERROR: entry %d sees a different packet\n", i);
          return -1;
        }

      for (j = 0; j < i; j++)
        {
          if (entries[i] == entries[j])
            {
              printf("    ERROR: queues %d and %d hold one chain\n", j, i);
              return -1;
            }
        }
    }

  return 0;
}

/****************************************************************************
 * Name: ref_case_holders_then_queues
 *
 * Description:
 *   Holders first, queues after: the packet gathers REF_FANOUT holders and
 *   each of them enqueues it somewhere of its own.  The first to enqueue
 *   keeps the buffer and the rest are given chains of their own, so all of
 *   the queues hold the one packet at the same time.
 *
 ****************************************************************************/

static int ref_case_holders_then_queues(void)
{
  struct iob_queue_s q[REF_FANOUT];
  FAR struct iob_s *entry[REF_FANOUT];
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *deq;
  int held = 0;
  int ret = -1;
  int i;

  for (i = 0; i < REF_FANOUT; i++)
    {
      IOB_QINIT(&q[i]);
      entry[i] = NULL;
    }

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  for (i = 1; i < REF_FANOUT; i++)
    {
      REF_CHECK(iob_ref(iob) == iob, "holder %d was refused\n", i);
      held++;
    }

  REF_CHECK(REF_COUNT(iob) == REF_FANOUT,
            "count is %u with %d holders\n", REF_COUNT(iob),
            REF_FANOUT);

  for (i = 0; i < REF_FANOUT; i++)
    {
      iob_add_queue(iob, &q[i]);
      held--;
      entry[i] = iob_peek_queue(&q[i]);
    }

  REF_CHECK(entry[0] == iob,
            "the first holder did not enqueue the buffer\n");
  REF_CHECK(ref_check_fanout(q, entry, REF_FANOUT) == 0,
            "the fan-out did not hold\n");

  /* Drain back to front, so the buffer that owns the payload goes last. */

  for (i = REF_FANOUT - 1; i >= 0; i--)
    {
      deq = iob_remove_queue(&q[i]);
      REF_CHECK(deq == entry[i], "queue %d gave back another chain\n", i);
      REF_CHECK(ref_payload_is(deq, g_ref_a, REF_PAYLOAD),
                "entry %d lost its payload on the way out\n", i);
      entry[i] = NULL;
      iob_free_chain(deq);
    }

  ret = 0;

errout:
  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  for (i = 0; i < REF_FANOUT; i++)
    {
      iob_free_queue(&q[i]);
    }

  return ret;
}

/****************************************************************************
 * Name: ref_case_queue_then_holders
 *
 * Description:
 *   The other order: the packet is queued first and gathers its holders
 *   after, each enqueueing what it was given.  A holder that comes after
 *   the queue is never handed the buffer, so what it enqueues goes in as
 *   itself.
 *
 *   Also the one-level-deep rule: a holder taken from a head refers to the
 *   payload rather than to that head, which leaves the head the sole owner
 *   of its own metadata.
 *
 ****************************************************************************/

static int ref_case_queue_then_holders(void)
{
  struct iob_queue_s q[REF_FANOUT];
  FAR struct iob_s *entry[REF_FANOUT];
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *mine = NULL;
  FAR struct iob_s *queued;
  FAR struct iob_s *deq;
  unsigned int offset;
  unsigned int len;
  unsigned int pktlen;
  int held = 0;
  int ret = -1;
  int i;

  for (i = 0; i < REF_FANOUT; i++)
    {
      IOB_QINIT(&q[i]);
      entry[i] = NULL;
    }

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  iob_add_queue(iob, &q[0]);
  held--;
  entry[0] = iob_peek_queue(&q[0]);
  REF_CHECK(entry[0] == iob, "the first enqueue did not take the buffer\n");

  for (i = 1; i < REF_FANOUT; i++)
    {
      mine = iob_ref(iob);
      REF_CHECK(mine == iob, "holder %d was not handed the buffer\n", i);

      /* Enqueueing transfers the reference, so stop tracking it as ours
       * before the call: a check that fails after this point must not leave
       * the cleanup below releasing what the queue now owns.  The first
       * queue keeps the chain, so this holder is given one of its own.
       */

      queued = mine;
      mine = NULL;

      iob_add_queue(queued, &q[i]);
      entry[i] = iob_peek_queue(&q[i]);
      REF_CHECK(entry[i] != NULL, "queue %d got nothing\n", i);
      REF_CHECK(entry[i] != iob,
                "queue %d took the chain the first queue holds\n", i);
    }

  REF_CHECK(ref_check_fanout(q, entry, REF_FANOUT) == 0,
            "the fan-out did not hold\n");

  /* A holder taken from a head trims a packet of its own, which leaves the
   * head where it was.
   */

  mine = iob_ref(entry[1]);
  REF_CHECK(mine == entry[1], "a holder taken from a head was refused\n");
  REF_CHECK(iob_unshare(&mine, true) == 0, "unshare failed\n");
  REF_CHECK(mine != entry[1], "unshare left a queued chain shared\n");
  REF_CHECK(ref_payload_is(mine, g_ref_a, REF_PAYLOAD),
            "it reads back differently\n");

  offset = entry[1]->io_offset;
  len = entry[1]->io_len;
  pktlen = entry[1]->io_pktlen;

  mine = iob_trimhead(mine, REF_TRIM);
  REF_CHECK(mine != NULL, "trimhead consumed the packet\n");
  REF_CHECK(entry[1]->io_offset == offset && entry[1]->io_len == len &&
            entry[1]->io_pktlen == pktlen,
            "trimming it moved the chain it came from\n");

  iob_free_chain(mine);
  mine = NULL;

  /* Drain front to back this time, so the payload owner goes first and the
   * heads over it outlive the buffer that was queued.
   */

  for (i = 0; i < REF_FANOUT; i++)
    {
      deq = iob_remove_queue(&q[i]);
      REF_CHECK(deq == entry[i], "queue %d gave back another chain\n", i);
      REF_CHECK(ref_payload_is(deq, g_ref_a, REF_PAYLOAD),
                "entry %d lost its payload on the way out\n", i);
      entry[i] = NULL;
      iob_free_chain(deq);
    }

  ret = 0;

errout:
  if (mine != NULL)
    {
      iob_free_chain(mine);
    }

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  for (i = 0; i < REF_FANOUT; i++)
    {
      iob_free_queue(&q[i]);
    }

  return ret;
}

/****************************************************************************
 * Name: ref_case_trim_queued_head
 *
 * Description:
 *   A partial read trims the chain where it lies, which retires its head
 *   buffer.  The queue marks the chain it holds on that head alone, so the
 *   mark has to go with the new one: a chain that stopped saying it is
 *   queued would be handed out to a second holder.
 *
 ****************************************************************************/

static int ref_case_trim_queued_head(void)
{
  struct iob_queue_s q;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *head = NULL;
  FAR struct iob_s *mine = NULL;
  FAR struct iob_s *deq;
  unsigned int first;
  unsigned int pktlen;
  unsigned int len;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q);

  /* A packet spanning two buffers, so that trimming the first away leaves
   * the chain with a head it did not start with.
   */

  iob = iob_tryalloc(false);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  len = IOB_BUFSIZE(iob) + 16;
  REF_CHECK(len <= sizeof(g_ref_chain), "a buffer of %u bytes is too big\n",
            len);
  REF_CHECK(iob_copyin(iob, g_ref_chain, len, 0, false) == (int)len,
            "could not build a chained packet\n");
  REF_CHECK(IOB_LINK_GET(iob) != NULL,
            "the packet did not span a chain\n");

  first = iob->io_len;
  pktlen = iob->io_pktlen;

  iob_add_queue(iob, &q);
  held--;

  /* The queue holds the only reference, which is what lets the chain be
   * trimmed where it lies rather than taken out first.
   */

  REF_CHECK(iob_peek_queue(&q) == iob, "peek returned another chain\n");
  REF_CHECK(REF_COUNT(iob) == 1, "the queued chain has %u holders\n",
            REF_COUNT(iob));
  REF_CHECK(REF_IS_QUEUED(iob), "the queue did not claim the chain\n");

  head = iob_trimhead_queue(&q, first);
  REF_CHECK(head != NULL, "the trim consumed the whole chain\n");
  REF_CHECK(head != iob, "the first buffer was not retired\n");
  REF_CHECK(iob_peek_queue(&q) == head,
            "the queue was left pointing at the old head\n");
  REF_CHECK(head->io_pktlen == pktlen - first,
            "the trim left %u of %u bytes\n", head->io_pktlen, pktlen);

  /* The chain is still in the queue, so it has to still say so. */

  REF_CHECK(REF_IS_QUEUED(head), "the new head lost the queue's mark\n");

  /* A second holder may read it, and is given metadata of its own as soon
   * as it asks, since the chain's one link field is spoken for.
   */

  mine = iob_ref(head);
  REF_CHECK(mine == head, "ref did not hand out the trimmed chain\n");
  REF_CHECK(iob_unshare(&mine, false) == 0, "unshare failed\n");
  REF_CHECK(mine != head, "unshare left the metadata shared\n");
  REF_CHECK(!REF_IS_QUEUED(mine), "the new holder came back queued\n");

  iob_free_chain(mine);
  mine = NULL;

  deq = iob_remove_queue(&q);
  REF_CHECK(deq == head, "the queue gave back another chain\n");
  REF_CHECK(!REF_IS_QUEUED(head), "dequeue left the chain marked queued\n");
  iob_free_chain(deq);
  head = NULL;

  /* Trimming a whole chain away stops at that chain's end.  io_flink holds
   * the queue's link to the chain behind it, so a trim that walked a null
   * link instead would step into one the queue still lists separately.
   */

  iob = iob_tryalloc(false);
  REF_CHECK(iob != NULL, "allocation failed\n");
  held = 1;
  REF_CHECK(iob_copyin(iob, g_ref_chain, len, 0, false) == (int)len,
            "could not build a chained packet\n");
  pktlen = iob->io_pktlen;
  iob_add_queue(iob, &q);
  held--;

  deq = ref_alloc_filled(g_ref_b, REF_PAYLOAD);
  REF_CHECK(deq != NULL, "allocation failed\n");
  iob_add_queue(deq, &q);
  REF_CHECK(iob_get_queue_entry_count(&q) == 2,
            "the queue holds %u chains\n", iob_get_queue_entry_count(&q));

  head = iob_trimhead_queue(&q, pktlen);
  REF_CHECK(head != NULL, "the trim gave back no chain\n");
  REF_CHECK(head->io_pktlen == 0, "the emptied chain carries %u bytes\n",
            head->io_pktlen);
  REF_CHECK(iob_get_queue_entry_count(&q) == 2,
            "the queue holds %u chains after the trim\n",
            iob_get_queue_entry_count(&q));
  REF_CHECK(iob_peek_queue(&q) == head,
            "the queue was left pointing elsewhere\n");

  deq = iob_remove_queue(&q);
  REF_CHECK(deq == head, "the queue gave back another chain\n");
  iob_free_chain(deq);
  head = NULL;

  deq = iob_remove_queue(&q);
  REF_CHECK(deq != NULL, "the chain behind it was lost\n");
  REF_CHECK(ref_payload_is(deq, g_ref_b, REF_PAYLOAD),
            "the chain behind it was rewritten\n");
  iob_free_chain(deq);

  ret = 0;

errout:
  if (mine != NULL)
    {
      iob_free_chain(mine);
    }

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q);
  return ret;
}

/****************************************************************************
 * Name: ref_case_queue_claim_oom
 *
 * Description:
 *   When nothing can be allocated for the later holder its packet is
 *   dropped and its reference released, as on any other queue-full
 *   condition, and the queue that already has the buffer is untouched.
 *
 ****************************************************************************/

static int ref_case_queue_claim_oom(void)
{
  struct iob_queue_s q1;
  struct iob_queue_s q2;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *deq;
  int nheads = 0;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q1);
  IOB_QINIT(&q2);

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;
  REF_CHECK(iob_ref(iob) == iob, "share failed\n");
  held++;

  iob_add_queue(iob, &q1);
  held--;

  /* Leave nothing to allocate from: the buffer pool first, then the header
   * pool, which iob_unshare() drains one head at a time.
   */

  ref_drain_pool();
  if (!ref_pool_is_dry())
    {
      printf("    SKIP: the buffer pool outgrows the test array\n");
      ret = 0;
      goto errout;
    }

#if CONFIG_IOB_EXTRA_HEADS > 0
  while (nheads < (int)nitems(g_ref_heads))
    {
      FAR struct iob_s *head = iob_ref(iob);

      if (iob_unshare(&head, false) < 0)
        {
          iob_free_chain(head);
          break;
        }

      g_ref_heads[nheads++] = head;
    }

  REF_CHECK(nheads > 0, "no head could be taken at all\n");
#endif

  iob_add_queue(iob, &q2);
  held--;

  REF_CHECK(iob_get_queue_entry_count(&q2) == 0,
            "a packet that could not be copied was enqueued\n");
  REF_CHECK(iob_get_queue_entry_count(&q1) == 1,
            "the first queue lost its chain\n");
  REF_CHECK(REF_COUNT(iob) == (unsigned int)(1 + nheads),
            "the buffer kept %u holders, expected %d\n",
            REF_COUNT(iob), 1 + nheads);
  REF_CHECK(ref_payload_is(iob, g_ref_a, REF_PAYLOAD),
            "the first queue's chain lost its payload\n");

  ret = 0;

errout:
#if CONFIG_IOB_EXTRA_HEADS > 0
  while (nheads > 0)
    {
      iob_free_chain(g_ref_heads[--nheads]);
    }
#endif

  ref_restore_pool();

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  deq = iob_remove_queue(&q1);
  if (deq != NULL)
    {
      iob_free_chain(deq);
    }

  iob_free_queue(&q1);
  iob_free_queue(&q2);
  return ret;
}

/****************************************************************************
 * Name: ref_case_update_pktlen_shared
 *
 * Description:
 *   A shared buffer reaches a device with io_pktlen already set to what is
 *   going out, so asking for that length is not a write.
 *
 ****************************************************************************/

static int ref_case_update_pktlen_shared(void)
{
  FAR struct iob_s *iob = NULL;
  unsigned int pktlen;
  int held = 0;
  int ret = -1;

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;
  REF_CHECK(iob_ref(iob) == iob, "share failed\n");
  held++;

  pktlen = iob->io_pktlen;
  REF_CHECK(iob_update_pktlen(iob, pktlen, false) == (int)pktlen,
            "update_pktlen refused a shared no-op\n");
  REF_CHECK(iob->io_pktlen == pktlen,
            "update_pktlen moved a shared packet\n");
  REF_CHECK(ref_payload_is(iob, g_ref_a, REF_PAYLOAD),
            "update_pktlen rewrote a shared payload\n");

  ret = 0;

errout:
  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  return ret;
}

#if CONFIG_IOB_EXTRA_HEADS > 0
/****************************************************************************
 * Name: ref_case_head_pool
 *
 * Description:
 *   With the buffer pool empty a head can only come from the header pool,
 *   so every one of them being available says the cases before this gave
 *   theirs back.
 *
 ****************************************************************************/

static int ref_case_head_pool(void)
{
  struct iob_queue_s q;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *head;
  FAR struct iob_s *deq;
  int nheads = 0;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q);

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;
  iob_add_queue(iob, &q);
  held--;

  ref_drain_pool();
  if (!ref_pool_is_dry())
    {
      printf("    SKIP: the buffer pool outgrows the test array\n");
      ret = 0;
      goto errout;
    }

  while (nheads < (int)nitems(g_ref_heads))
    {
      head = iob_ref(iob);
      REF_CHECK(head != NULL, "head %d of %d is missing from the pool\n",
                nheads, (int)nitems(g_ref_heads));
      g_ref_heads[nheads++] = head;
    }

  ret = 0;

errout:
  while (nheads > 0)
    {
      iob_free_chain(g_ref_heads[--nheads]);
    }

  ref_restore_pool();

  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  deq = iob_remove_queue(&q);
  if (deq != NULL)
    {
      iob_free_chain(deq);
    }

  iob_free_queue(&q);
  return ret;
}
#endif

/****************************************************************************
 * Name: ref_thread
 *
 * Description:
 *   Take and release a holder slot in a loop, so that the count is driven
 *   from several CPUs at once.
 *
 ****************************************************************************/

static FAR void *ref_thread(FAR void *arg)
{
  FAR struct ref_thread_s *ctx = arg;
  FAR struct iob_s *mine;
  int i;

  for (i = 0; i < ctx->loops; i++)
    {
      mine = iob_ref(ctx->iob);
      if (mine != ctx->iob)
        {
          ctx->ret = -1;
          break;
        }

      iob_free_chain(mine);
    }

  return NULL;
}

/****************************************************************************
 * Name: ref_release_thread
 *
 * Description:
 *   Release one holder slot, to be raced against the holder that the queue
 *   gives up at the same moment.
 *
 ****************************************************************************/

static FAR void *ref_release_thread(FAR void *arg)
{
  FAR struct ref_thread_s *ctx = arg;

  iob_free_chain(ctx->iob);
  return NULL;
}

/****************************************************************************
 * Name: ref_run_threads
 *
 * Description:
 *   Run ref_thread() on every context and collect the results.
 *
 ****************************************************************************/

static int ref_run_threads(FAR struct ref_thread_s *ctx,
                           FAR struct iob_s *iob, int loops)
{
  pthread_t tid[REF_THREADS];
  int started = 0;
  int ret = 0;
  int i;

  for (i = 0; i < REF_THREADS; i++)
    {
      ctx[i].iob = iob;
      ctx[i].loops = loops;
      ctx[i].ret = 0;

      if (pthread_create(&tid[i], NULL, ref_thread, &ctx[i]) != 0)
        {
          break;
        }

      started++;
    }

  for (i = 0; i < started; i++)
    {
      pthread_join(tid[i], NULL);
    }

  if (started != REF_THREADS)
    {
      printf("    ERROR: only %d of %d threads started\n", started,
             REF_THREADS);
      return -1;
    }

  for (i = 0; i < REF_THREADS; i++)
    {
      if (ctx[i].ret != 0)
        {
          printf("    ERROR: thread %d could not take a holder slot\n", i);
          ret = -1;
        }
    }

  return ret;
}

/****************************************************************************
 * Name: ref_case_concurrent
 *
 * Description:
 *   The count has to survive being driven from several CPUs, both where the
 *   buffer itself is handed out and where every holder needs one of its
 *   own.
 *
 ****************************************************************************/

static int ref_case_concurrent(void)
{
  struct ref_thread_s ctx[REF_THREADS];
  struct iob_queue_s q;
  FAR struct iob_s *iob = NULL;
  FAR struct iob_s *deq;
  int held = 0;
  int ret = -1;

  IOB_QINIT(&q);

  iob = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
  if (iob == NULL)
    {
      printf("    ERROR: allocation failed\n");
      return -1;
    }

  held = 1;

  /* Unqueued: every thread is handed the buffer itself, so this is the
   * count under contention and nothing else.
   */

  REF_CHECK(ref_run_threads(ctx, iob, REF_THREAD_LOOPS) == 0,
            "the unqueued round failed\n");
  REF_CHECK(REF_COUNT(iob) == 1,
            "count is %u after %d balanced pairs\n", REF_COUNT(iob),
            REF_THREADS * REF_THREAD_LOOPS);
  REF_CHECK(ref_payload_is(iob, g_ref_a, REF_PAYLOAD),
            "the payload changed under contention\n");

  /* Queued: every thread needs a holder of its own instead, which drives
   * the allocation and the release of the payload reference as well.
   */

  iob_add_queue(iob, &q);
  held--;

  REF_CHECK(ref_run_threads(ctx, iob, REF_THREAD_LOOPS / 4) == 0,
            "the queued round failed\n");
  REF_CHECK(REF_COUNT(iob) == 1,
            "the payload owner kept %u holders\n", REF_COUNT(iob));
  REF_CHECK(ref_payload_is(iob, g_ref_a, REF_PAYLOAD),
            "the payload changed under contention\n");

  deq = iob_remove_queue(&q);
  REF_CHECK(deq == iob, "the queue gave back another buffer\n");
  iob_free_chain(deq);

  ret = 0;

errout:
  while (held-- > 0)
    {
      iob_free_chain(iob);
    }

  iob_free_queue(&q);
  return ret;
}

/****************************************************************************
 * Name: ref_case_race_queue_link
 *
 * Description:
 *   Two holders release the same queued buffer at once, one of them while
 *   the queue's link to the next chain is still in place.  Whichever turns
 *   out to be the last holder may only read that link once it is its own,
 *   so the other one never reports or rewrites the chain behind it.
 *
 *   The window is narrow, so this is a repeated attempt rather than a
 *   proof; what it checks is that both chains and the pool came through.
 *
 ****************************************************************************/

static int ref_case_race_queue_link(void)
{
  struct ref_thread_s ctx;
  struct iob_queue_s q;
  pthread_t tid;
  FAR struct iob_s *a;
  FAR struct iob_s *b;
  FAR struct iob_s *deq;
  int navail;
  int round;

  for (round = 0; round < REF_RACE_ROUNDS; round++)
    {
      IOB_QINIT(&q);
      navail = iob_navail(false);

      a = ref_alloc_filled(g_ref_a, REF_PAYLOAD);
      b = ref_alloc_filled(g_ref_b, REF_PAYLOAD);
      if (a == NULL || b == NULL)
        {
          printf("    ERROR: allocation failed in round %d\n", round);
          if (a != NULL)
            {
              iob_free_chain(a);
            }

          if (b != NULL)
            {
              iob_free_chain(b);
            }

          return -1;
        }

      iob_ref(a);

      iob_add_queue(a, &q);
      iob_add_queue(b, &q);

      ctx.iob = a;
      ctx.loops = 0;
      ctx.ret = 0;

      if (pthread_create(&tid, NULL, ref_release_thread, &ctx) != 0)
        {
          printf("    ERROR: pthread_create failed in round %d\n", round);
          iob_free_chain(a);
          iob_free_queue(&q);
          return -1;
        }

      deq = iob_remove_queue(&q);
      if (deq != a)
        {
          printf("    ERROR: the first chain changed in round %d\n", round);
          pthread_join(tid, NULL);
          return -1;
        }

      iob_free_chain(deq);

      deq = iob_remove_queue(&q);
      pthread_join(tid, NULL);

      if (deq != b)
        {
          printf("    ERROR: the queue lost a chain in round %d\n", round);
          return -1;
        }

      if (!ref_payload_is(deq, g_ref_b, REF_PAYLOAD))
        {
          printf("    ERROR: the next chain was rewritten in round %d\n",
                 round);
          iob_free_chain(deq);
          return -1;
        }

      iob_free_chain(deq);

      if (iob_navail(false) != navail)
        {
          printf("    ERROR: round %d leaked: %d -> %d\n", round, navail,
                 iob_navail(false));
          return -1;
        }
    }

  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_iob_refs
 ****************************************************************************/

int test_iob_refs(void)
{
  static const struct ref_case_s cases[] =
  {
    {
      "holder count", ref_case_basic
    },
    {
      "ref a chain", ref_case_ref_chain
    },
    {
      "copy a chain mid-queue", ref_case_copy_queued_middle
    },
    {
      "release with queue link", ref_case_free_queued_link
    },
    {
      "release a shared chain", ref_case_release_chain
    },
    {
      "ref answers", ref_case_ref_answers
    },
    {
      "ref carries metadata", ref_case_ref_metadata
    },
    {
      "unshare", ref_case_unshare
    },
    {
      "queue claim", ref_case_queue_claim
    },
    {
      "holders then queues", ref_case_holders_then_queues
    },
    {
      "queue then holders", ref_case_queue_then_holders
    },
    {
      "trim a queued chain head", ref_case_trim_queued_head
    },
    {
      "queue claim out of memory", ref_case_queue_claim_oom
    },
    {
      "update_pktlen when shared", ref_case_update_pktlen_shared
    },
#if CONFIG_IOB_EXTRA_HEADS > 0
    {
      "header pool returns", ref_case_head_pool
    },
#endif
    {
      "concurrent holders", ref_case_concurrent
    },
    {
      "release against a queue", ref_case_race_queue_link
    }
  };

  int navail;
  int after;
  int ret;
  int i;

  printf("\n=== Test 16: IOB Reference Counting ===\n");
  printf("CONFIG_IOB_EXTRA_HEADS=%d, payload=%d bytes\n",
         CONFIG_IOB_EXTRA_HEADS, REF_PAYLOAD);

  memset(g_ref_a, REF_PATTERN_A, sizeof(g_ref_a));
  memset(g_ref_b, REF_PATTERN_B, sizeof(g_ref_b));
  memset(g_ref_chain, REF_PATTERN_A, sizeof(g_ref_chain));

  for (i = 0; i < (int)nitems(cases); i++)
    {
      navail = iob_navail(false);

      ret = cases[i].run();
      if (ret < 0)
        {
          printf("\nERROR: case '%s' failed\n", cases[i].name);
          return ret;
        }

      after = iob_navail(false);
      if (after != navail)
        {
          printf("\nERROR: case '%s' left %d of %d IOBs behind\n",
                 cases[i].name, navail - after, navail);
          return -1;
        }

      printf("  %-28s PASS\n", cases[i].name);
    }

  printf("Test 16 PASSED\n");
  return 0;
}
