/****************************************************************************
 * apps/benchmarks/ramspeed/ramspeed_main.c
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
#include <nuttx/clock.h>
#include <nuttx/irq.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <inttypes.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define RAMSPEED_PREFIX "RAM Speed: "

#define TEST_MEMCPY   (1 << 0)
#define TEST_MEMSET   (1 << 1)
#define TEST_MEMMOVE  (1 << 2)
#define TEST_MEMCMP   (1 << 3)
#define TEST_MEMCHR   (1 << 4)
#define TEST_STRLEN   (1 << 5)
#define TEST_STRCMP    (1 << 6)
#define TEST_STRCPY   (1 << 7)
#define TEST_STRCHR   (1 << 8)
#define TEST_STRNCMP  (1 << 9)
#define TEST_STRNCPY  (1 << 10)
#define TEST_STRNLEN  (1 << 11)
#define TEST_STPCPY   (1 << 12)
#define TEST_STRRCHR  (1 << 13)
#define TEST_STRCHRNUL (1 << 14)
#define TEST_ALL      0xffff

#if defined(UINTPTR_MAX) && UINTPTR_MAX > 0xFFFFFFFF
#  define MEM_UNIT         uint64_t
#  define MEM_ALIGN_MASK   0x7
#else
#  define MEM_UNIT         uint32_t
#  define MEM_ALIGN_MASK   0x3
#endif

#define COPY32 *d32 = *s32; d32++; s32++;
#define COPY8 *d8 = *s8; d8++; s8++;
#define SET32(x) *d32 = x; d32++;
#define SET8(x) *d8 = x; d8++;
#define REPEAT8(expr) expr expr expr expr expr expr expr expr

#define OPTARG_TO_VALUE(value, type, base) \
  do \
  { \
    FAR char *ptr; \
    value = (type)strtoul(optarg, &ptr, base); \
    if (*ptr != '\0') \
      { \
        printf(RAMSPEED_PREFIX "Parameter error: -%c %s\n", ch, optarg); \
        show_usage(argv[0], EXIT_FAILURE); \
      } \
  } while (0)

  #if !defined(CONFIG_BUILD_KERNEL) && !defined(CONFIG_BUILD_PROTECTED)
  #  define HAS_IRQ_CONTROL 1
  #else
  #  define HAS_IRQ_CONTROL 0
  #endif

  #if HAS_IRQ_CONTROL
  #  define ENABLE_IRQ(flags) leave_critical_section(flags);
  #  define DISABLE_IRQ(flags) flags=enter_critical_section();
  #else
  #  define ENABLE_IRQ(flags) (void)flags;
  #  define DISABLE_IRQ(flags) (void)flags;
  #endif

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct ramspeed_s
{
  FAR void *dest;
  FAR const void *src;
  size_t size;
  uint8_t value;
  uint32_t repeat_num;
  uint32_t test_mask;
  bool irq_disable;
  bool allocate_rw_address;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: show_usage
 ****************************************************************************/

static void show_usage(FAR const char *progname, int exitcode)
{
  printf("\nUsage: %s -a -r <hex-address> -w <hex-address> -s <decimal-size>"
         " -v <hex-value>[0x00] -n <decimal-repeat number>[100]"
         " -t <test-type> -i\n",
         progname);
  printf("\nWhere:\n");
  printf("  -a allocate RW buffers on heap. Overwrites -r and -w option.\n");
  printf("  -r <hex-address> read address.\n");
  printf("  -w <hex-address> write address.\n");
  printf("  -s <decimal-size> number of memory locations (in bytes).\n");
  printf("  -v <hex-value> value to fill in memory"
         " [default value: 0x00].\n");
  printf("  -n <decimal-repeat num> number of repetitions"
         " [default value: 100].\n");
  printf("  -t <test-type> test type: all, memcpy, memset, memmove,\n"
         "     memcmp, memchr, strlen, strcmp, strcpy, strchr, strncmp,\n"
         "     strncpy, strnlen, stpcpy, strrchr, strchrnul"
         " [default: memcpy,memset].\n");
  #if HAS_IRQ_CONTROL
  printf("  -i turn off interrupts while testing"
         " [default value: false].\n");
  #endif
  exit(exitcode);
}

/****************************************************************************
 * Name: parse_commandline
 ****************************************************************************/

static void parse_commandline(int argc, FAR char **argv,
                              FAR struct ramspeed_s *info)
{
  int ch;

  memset(info, 0, sizeof(struct ramspeed_s));
  info->repeat_num = 100;
  info->test_mask = TEST_MEMCPY | TEST_MEMSET;

  if (argc < 4)
    {
      printf(RAMSPEED_PREFIX "Missing required arguments\n");
      show_usage(argv[0], EXIT_FAILURE);
    }

  while ((ch = getopt(argc, argv, "r:w:s:v:n:t:ia")) != ERROR)
    {
      switch (ch)
        {
          case 'a':
            info->allocate_rw_address = true;
            break;
          case 'r':
            OPTARG_TO_VALUE(info->src, const void *, 16);
            if (((uintptr_t)info->src & MEM_ALIGN_MASK) != 0)
              {
                printf(RAMSPEED_PREFIX "<read-adress> must align %p\n",
                       info->src);
                exit(EXIT_FAILURE);
              }

            break;
          case 'w':
            OPTARG_TO_VALUE(info->dest, void *, 16);
            if (((uintptr_t)info->dest & MEM_ALIGN_MASK) != 0)
              {
                printf(RAMSPEED_PREFIX "<write-adress> must align %p\n",
                       info->dest);
                exit(EXIT_FAILURE);
              }
            break;
          case 's':
            OPTARG_TO_VALUE(info->size, size_t, 10);
            if (info->size < 32)
              {
                printf(RAMSPEED_PREFIX "<size> must >= 32\n");
                exit(EXIT_FAILURE);
              }

            break;
          case 'v':
            OPTARG_TO_VALUE(info->value, uint8_t, 16);
            break;
          case 'n':
            OPTARG_TO_VALUE(info->repeat_num, uint32_t, 10);
            if (info->repeat_num == 0)
              {
                printf(RAMSPEED_PREFIX "<repeat number> must > 0\n");
                exit(EXIT_FAILURE);
              }

            break;
          #if HAS_IRQ_CONTROL
          case 'i':
            info->irq_disable = true;
            break;
          #endif
          case 't':
            if (strcmp(optarg, "all") == 0)
              {
                info->test_mask = TEST_ALL;
              }
            else if (strcmp(optarg, "memcpy") == 0)
              {
                info->test_mask = TEST_MEMCPY;
              }
            else if (strcmp(optarg, "memset") == 0)
              {
                info->test_mask = TEST_MEMSET;
              }
            else if (strcmp(optarg, "memmove") == 0)
              {
                info->test_mask = TEST_MEMMOVE;
              }
            else if (strcmp(optarg, "memcmp") == 0)
              {
                info->test_mask = TEST_MEMCMP;
              }
            else if (strcmp(optarg, "memchr") == 0)
              {
                info->test_mask = TEST_MEMCHR;
              }
            else if (strcmp(optarg, "strlen") == 0)
              {
                info->test_mask = TEST_STRLEN;
              }
            else if (strcmp(optarg, "strcmp") == 0)
              {
                info->test_mask = TEST_STRCMP;
              }
            else if (strcmp(optarg, "strcpy") == 0)
              {
                info->test_mask = TEST_STRCPY;
              }
            else if (strcmp(optarg, "strchr") == 0)
              {
                info->test_mask = TEST_STRCHR;
              }
            else if (strcmp(optarg, "strncmp") == 0)
              {
                info->test_mask = TEST_STRNCMP;
              }
            else if (strcmp(optarg, "strncpy") == 0)
              {
                info->test_mask = TEST_STRNCPY;
              }
            else if (strcmp(optarg, "strnlen") == 0)
              {
                info->test_mask = TEST_STRNLEN;
              }
            else if (strcmp(optarg, "stpcpy") == 0)
              {
                info->test_mask = TEST_STPCPY;
              }
            else if (strcmp(optarg, "strrchr") == 0)
              {
                info->test_mask = TEST_STRRCHR;
              }
            else if (strcmp(optarg, "strchrnul") == 0)
              {
                info->test_mask = TEST_STRCHRNUL;
              }
            else
              {
                printf(RAMSPEED_PREFIX "Unknown test type: %s\n", optarg);
                show_usage(argv[0], EXIT_FAILURE);
              }

            break;
          case '?':
            printf(RAMSPEED_PREFIX "Unknown option: %c\n", (char)optopt);
            show_usage(argv[0], EXIT_FAILURE);
            break;
        }
    }

  if (!info->allocate_rw_address && info->dest == NULL)
    {
      /* We allow only set write address to test memset only.
       * But if need test read by specific address, need write address also.
       */

      printf(RAMSPEED_PREFIX "Required Address Failed\n");
      goto out;
    }
  else if (info->allocate_rw_address)
    {
      if (info->size == 0)
        {
          printf(RAMSPEED_PREFIX "Required Size Failed\n");
          goto out;
        }

      /* We need to automatically apply for memory */

      printf(RAMSPEED_PREFIX "Allocate RW buffers on heap\n");
      info->dest = malloc(info->size);
      if (info->dest == NULL)
        {
          printf(RAMSPEED_PREFIX "Dest Alloc Memory Failed!\n");
          goto out;
        }

      info->src = malloc(info->size);
      if (info->src == NULL)
        {
          printf(RAMSPEED_PREFIX "Src Alloc Memory Failed!\n");
          goto out;
        }
    }

  /* Print info */

  printf(RAMSPEED_PREFIX "Write address: %p\n", info->dest);
  printf(RAMSPEED_PREFIX "Read address: %p\n", info->src);
  printf(RAMSPEED_PREFIX "Size: %zu bytes\n", info->size);
  printf(RAMSPEED_PREFIX "Value: 0x%02x\n", info->value);
  printf(RAMSPEED_PREFIX "Repeat number: %" PRIu32 "\n", info->repeat_num);
  printf(RAMSPEED_PREFIX "Interrupts disabled: %s\n",
         info->irq_disable ? "true" : "false");

  return;

out:
  show_usage(argv[0], EXIT_FAILURE);
}

/****************************************************************************
 * Name: get_timestamp
 ****************************************************************************/

static uint32_t get_timestamp(void)
{
  struct timespec ts;
  uint32_t us;

#ifdef CONFIG_BENCHMARK_RAMSPEED_PERFTIME
  perf_convert(perf_gettime(), &ts);
#else
  clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
  us = ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
  return us;
}

/****************************************************************************
 * Name: get_time_elaps
 ****************************************************************************/

static uint32_t get_time_elaps(uint32_t prev_time)
{
  uint32_t act_time = get_timestamp();

  /* If there is no overflow in sys_time simple subtract */

  if (act_time >= prev_time)
    {
      prev_time = act_time - prev_time;
    }
  else
    {
      prev_time = UINT32_MAX - prev_time + 1;
      prev_time += act_time;
    }

  return prev_time;
}

/****************************************************************************
 * Name: internal_memcpy
 ****************************************************************************/

static void *internal_memcpy(FAR void *dst, FAR const void *src, size_t len)
{
  FAR uint8_t *d8 = dst;
  FAR const uint8_t *s8 = src;

  uintptr_t d_align = (uintptr_t)d8 & MEM_ALIGN_MASK;
  uintptr_t s_align = (uintptr_t)s8 & MEM_ALIGN_MASK;
  FAR uint32_t *d32;
  FAR const uint32_t *s32;

  /* Byte copy for unaligned memories */

  if (s_align != d_align)
    {
      while (len > 32)
        {
          REPEAT8(COPY8);
          REPEAT8(COPY8);
          REPEAT8(COPY8);
          REPEAT8(COPY8);
          len -= 32;
        }

      while (len)
        {
          COPY8;
          len--;
        }

      return dst;
    }

  /* Make the memories aligned */

  if (d_align)
    {
      d_align = MEM_ALIGN_MASK + 1 - d_align;
      while (d_align && len)
        {
          COPY8;
          d_align--;
          len--;
        }
    }

  d32 = (FAR uint32_t *)d8;
  s32 = (FAR uint32_t *)s8;
  while (len > 32)
    {
      REPEAT8(COPY32);
      len -= 32;
    }

  while (len > 4)
    {
      COPY32;
      len -= 4;
    }

  d8 = (FAR uint8_t *)d32;
  s8 = (FAR const uint8_t *)s32;
  while (len)
    {
      COPY8;
      len--;
    }

  return dst;
}

/****************************************************************************
 * Name: internal_memset
 ****************************************************************************/

static void internal_memset(FAR void *dst, uint8_t v, size_t len)
{
  FAR uint8_t *d8 = (FAR uint8_t *)dst;
  uintptr_t d_align = (uintptr_t) d8 & MEM_ALIGN_MASK;
  FAR uint32_t v32;
  FAR uint32_t *d32;

  /* Make the address aligned */

  if (d_align)
    {
      d_align = MEM_ALIGN_MASK + 1 - d_align;
      while (d_align && len)
        {
          SET8(v);
          len--;
          d_align--;
        }
    }

  v32 = (uint32_t)v + ((uint32_t)v << 8)
        + ((uint32_t)v << 16) + ((uint32_t)v << 24);

  d32 = (FAR uint32_t *)d8;

  while (len > 32)
    {
      REPEAT8(SET32(v32));
      len -= 32;
    }

  while (len > 4)
    {
      SET32(v32);
      len -= 4;
    }

  d8 = (FAR uint8_t *)d32;
  while (len)
    {
      SET8(v);
      len--;
    }
}

/****************************************************************************
 * Name: internal_memmove
 ****************************************************************************/

static void *internal_memmove(FAR void *dst, FAR const void *src,
                              size_t len)
{
  FAR uint8_t *d8 = dst;
  FAR const uint8_t *s8 = src;

  if (d8 <= s8 || d8 >= s8 + len)
    {
      while (len--)
        {
          *d8++ = *s8++;
        }
    }
  else
    {
      d8 += len;
      s8 += len;
      while (len--)
        {
          *--d8 = *--s8;
        }
    }

  return dst;
}

/****************************************************************************
 * Name: internal_memcmp
 ****************************************************************************/

static int internal_memcmp(FAR const void *p1, FAR const void *p2,
                           size_t len)
{
  FAR const uint8_t *s1 = p1;
  FAR const uint8_t *s2 = p2;

  while (len--)
    {
      if (*s1 != *s2)
        {
          return *s1 - *s2;
        }

      s1++;
      s2++;
    }

  return 0;
}

/****************************************************************************
 * Name: internal_memchr
 ****************************************************************************/

static FAR void *internal_memchr(FAR const void *p, int c, size_t len)
{
  FAR const uint8_t *s = p;
  uint8_t ch = (uint8_t)c;

  while (len--)
    {
      if (*s == ch)
        {
          return (FAR void *)s;
        }

      s++;
    }

  return NULL;
}

/****************************************************************************
 * Name: internal_strlen
 ****************************************************************************/

static size_t internal_strlen(FAR const char *s)
{
  FAR const char *p = s;

  while (*p)
    {
      p++;
    }

  return p - s;
}

/****************************************************************************
 * Name: internal_strcmp
 ****************************************************************************/

static int internal_strcmp(FAR const char *s1, FAR const char *s2)
{
  while (*s1 && *s1 == *s2)
    {
      s1++;
      s2++;
    }

  return (uint8_t)*s1 - (uint8_t)*s2;
}

/****************************************************************************
 * Name: internal_strcpy
 ****************************************************************************/

static FAR char *internal_strcpy(FAR char *dst, FAR const char *src)
{
  FAR char *d = dst;

  while ((*d++ = *src++) != '\0');

  return dst;
}

/****************************************************************************
 * Name: internal_strchr
 ****************************************************************************/

static FAR char *internal_strchr(FAR const char *s, int c)
{
  char ch = (char)c;

  while (*s)
    {
      if (*s == ch)
        {
          return (FAR char *)s;
        }

      s++;
    }

  return ch == '\0' ? (FAR char *)s : NULL;
}

/****************************************************************************
 * Name: internal_strncmp
 ****************************************************************************/

static int internal_strncmp(FAR const char *s1, FAR const char *s2,
                            size_t n)
{
  while (n-- && *s1 && *s1 == *s2)
    {
      s1++;
      s2++;
    }

  return n == (size_t)-1 ? 0 : (uint8_t)*s1 - (uint8_t)*s2;
}

/****************************************************************************
 * Name: internal_strncpy
 ****************************************************************************/

static FAR char *internal_strncpy(FAR char *dst, FAR const char *src,
                                  size_t n)
{
  FAR char *d = dst;

  while (n && (*d++ = *src++) != '\0')
    {
      n--;
    }

  while (n--)
    {
      *d++ = '\0';
    }

  return dst;
}

/****************************************************************************
 * Name: internal_strnlen
 ****************************************************************************/

static size_t internal_strnlen(FAR const char *s, size_t maxlen)
{
  FAR const char *p = s;

  while (maxlen-- && *p)
    {
      p++;
    }

  return p - s;
}

/****************************************************************************
 * Name: internal_stpcpy
 ****************************************************************************/

static FAR char *internal_stpcpy(FAR char *dst, FAR const char *src)
{
  while ((*dst = *src) != '\0')
    {
      dst++;
      src++;
    }

  return dst;
}

/****************************************************************************
 * Name: internal_strrchr
 ****************************************************************************/

static FAR char *internal_strrchr(FAR const char *s, int c)
{
  char ch = (char)c;
  FAR const char *last = NULL;

  do
    {
      if (*s == ch)
        {
          last = s;
        }
    }
  while (*s++);

  return (FAR char *)last;
}

/****************************************************************************
 * Name: internal_strchrnul
 ****************************************************************************/

static FAR char *internal_strchrnul(FAR const char *s, int c)
{
  char ch = (char)c;

  while (*s)
    {
      if (*s == ch)
        {
          return (FAR char *)s;
        }

      s++;
    }

  return (FAR char *)s;
}

/****************************************************************************
 * Name: fill_string
 ****************************************************************************/

static void fill_string(FAR char *buf, size_t len)
{
  size_t i;

  for (i = 0; i < len - 1; i++)
    {
      buf[i] = 'A' + (i % 26);
    }

  buf[len - 1] = '\0';
}

/****************************************************************************
 * Name: print_rate
 ****************************************************************************/

static void print_rate(FAR const char *name, uint64_t bytes,
                       uint32_t cost_time)
{
  double rate;

  if (cost_time == 0)
    {
      printf(RAMSPEED_PREFIX
             "Time-consuming is too short,"
             " please increase the <repeat number>\n");
      return;
    }

  rate = (double)bytes / 1024 / (cost_time / 1000000.0);
  printf(RAMSPEED_PREFIX
         "%s Rate = %.3f KB/s\t[cost: %.3f ms]\n",
         name, rate, cost_time / 1000.0f);
}

/****************************************************************************
 * Name: memcpy_speed_test
 ****************************************************************************/

static void memcpy_speed_test(FAR void *dest, FAR const void *src,
                              size_t size, uint32_t repeat_cnt,
                              bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;

  printf("______memcpy performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access ______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32  " KBytes access ______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          memcpy(dest, src, step);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          internal_memcpy(dest, src, step);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      print_rate("system memcpy():\t", total_size, cost_time_system);
      print_rate("internal memcpy():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: memset_speed_test
 ****************************************************************************/

static void memset_speed_test(FAR void *dest, uint8_t value,
                              size_t size, uint32_t repeat_num,
                              bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;

  printf("______memset performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_num;

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32  " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_num; cnt++)
        {
          memset(dest, value, step);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_num; cnt++)
        {
          internal_memset(dest, value, step);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      print_rate("system memset():\t", total_size, cost_time_system);
      print_rate("internal memset():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: memmove_speed_test
 ****************************************************************************/

static void memmove_speed_test(FAR void *dest, FAR const void *src,
                               size_t size, uint32_t repeat_cnt,
                               bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;

  printf("______memmove performance______\n");

  /* The overlapping move below writes to src + step / 4, so it touches
   * step * 5 / 4 bytes. Stop before that span leaves the buffer, otherwise
   * the final step corrupts whatever the allocator placed after it.
   */

  for (step = 32; step + step / 4 <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      /* Test overlapping forward: dest = src + step/4 */

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          memmove((FAR char *)src + step / 4, src, step);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          internal_memmove((FAR char *)src + step / 4, src, step);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      print_rate("system memmove():\t", total_size, cost_time_system);
      print_rate("internal memmove():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: memcmp_speed_test
 ****************************************************************************/

static void memcmp_speed_test(FAR const void *src1, FAR const void *src2,
                              size_t size, uint32_t repeat_cnt,
                              bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile int result;

  printf("______memcmp performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = memcmp(src1, src2, step);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_memcmp(src1, src2, step);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system memcmp():\t", total_size, cost_time_system);
      print_rate("internal memcmp():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: memchr_speed_test
 ****************************************************************************/

static void memchr_speed_test(FAR const void *src, size_t size,
                              uint32_t repeat_cnt, bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile FAR void *result;

  printf("______memchr performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      /* Search for a byte that doesn't exist to force full scan */

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = memchr(src, 0xff, step);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_memchr(src, 0xff, step);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system memchr():\t", total_size, cost_time_system);
      print_rate("internal memchr():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strlen_speed_test
 ****************************************************************************/

static void strlen_speed_test(FAR void *buf, size_t size,
                              uint32_t repeat_cnt, bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile size_t result;

  printf("______strlen performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(buf, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = strlen(buf);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_strlen(buf);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system strlen():\t", total_size, cost_time_system);
      print_rate("internal strlen():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strcmp_speed_test
 ****************************************************************************/

static void strcmp_speed_test(FAR void *buf1, FAR void *buf2,
                              size_t size, uint32_t repeat_cnt,
                              bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile int result;

  printf("______strcmp performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(buf1, step);
      fill_string(buf2, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = strcmp(buf1, buf2);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_strcmp(buf1, buf2);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system strcmp():\t\t", total_size, cost_time_system);
      print_rate("internal strcmp():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strcpy_speed_test
 ****************************************************************************/

static void strcpy_speed_test(FAR void *dest, FAR void *src,
                              size_t size, uint32_t repeat_cnt,
                              bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;

  printf("______strcpy performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(src, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          strcpy(dest, src);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          internal_strcpy(dest, src);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      print_rate("system strcpy():\t", total_size, cost_time_system);
      print_rate("internal strcpy():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strchr_speed_test
 ****************************************************************************/

static void strchr_speed_test(FAR void *buf, size_t size,
                              uint32_t repeat_cnt, bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile FAR char *result;

  printf("______strchr performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(buf, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      /* Search for char not in string to force full scan */

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = strchr(buf, '0');
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_strchr(buf, '0');
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system strchr():\t", total_size, cost_time_system);
      print_rate("internal strchr():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strncmp_speed_test
 ****************************************************************************/

static void strncmp_speed_test(FAR void *buf1, FAR void *buf2,
                               size_t size, uint32_t repeat_cnt,
                               bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile int result;

  printf("______strncmp performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(buf1, step);
      fill_string(buf2, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = strncmp(buf1, buf2, step);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_strncmp(buf1, buf2, step);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system strncmp():\t", total_size, cost_time_system);
      print_rate("internal strncmp():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strncpy_speed_test
 ****************************************************************************/

static void strncpy_speed_test(FAR void *dest, FAR void *src,
                               size_t size, uint32_t repeat_cnt,
                               bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;

  printf("______strncpy performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(src, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          strncpy(dest, src, step);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          internal_strncpy(dest, src, step);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      print_rate("system strncpy():\t", total_size, cost_time_system);
      print_rate("internal strncpy():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strnlen_speed_test
 ****************************************************************************/

static void strnlen_speed_test(FAR void *buf, size_t size,
                               uint32_t repeat_cnt, bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile size_t result;

  printf("______strnlen performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(buf, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = strnlen(buf, step);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_strnlen(buf, step);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system strnlen():\t", total_size, cost_time_system);
      print_rate("internal strnlen():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: stpcpy_speed_test
 ****************************************************************************/

static void stpcpy_speed_test(FAR void *dest, FAR void *src,
                              size_t size, uint32_t repeat_cnt,
                              bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;

  printf("______stpcpy performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(src, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          stpcpy(dest, src);
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          internal_stpcpy(dest, src);
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      print_rate("system stpcpy():\t", total_size, cost_time_system);
      print_rate("internal stpcpy():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strrchr_speed_test
 ****************************************************************************/

static void strrchr_speed_test(FAR void *buf, size_t size,
                               uint32_t repeat_cnt, bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile FAR char *result;

  printf("______strrchr performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(buf, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      /* Search for char not in string to force full scan */

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = strrchr(buf, '0');
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_strrchr(buf, '0');
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system strrchr():\t", total_size, cost_time_system);
      print_rate("internal strrchr():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Name: strchrnul_speed_test
 ****************************************************************************/

static void strchrnul_speed_test(FAR void *buf, size_t size,
                                 uint32_t repeat_cnt, bool irq_disable)
{
  uint32_t start_time;
  uint32_t cost_time_system;
  uint32_t cost_time_internal;
  uint32_t cnt;
  uint32_t step;
  uint64_t total_size;
  irqstate_t flags = 0;
  volatile FAR char *result;

  printf("______strchrnul performance______\n");

  for (step = 32; step <= size; step <<= 1)
    {
      total_size = (uint64_t)step * (uint64_t)repeat_cnt;
      fill_string(buf, step);

      if (step < 1024)
        {
          printf("______Perform %" PRIu32 " Bytes access______\n", step);
        }
      else
        {
          printf("______Perform %" PRIu32 " KBytes access______\n",
                 step / 1024);
        }

      /* Search for char not in string to force full scan */

      if (irq_disable)
        {
          DISABLE_IRQ(flags);
        }

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = strchrnul(buf, '0');
        }

      cost_time_system = get_time_elaps(start_time);

      start_time = get_timestamp();

      for (cnt = 0; cnt < repeat_cnt; cnt++)
        {
          result = internal_strchrnul(buf, '0');
        }

      cost_time_internal = get_time_elaps(start_time);

      if (irq_disable)
        {
          ENABLE_IRQ(flags);
        }

      (void)result;
      print_rate("system strchrnul():\t", total_size, cost_time_system);
      print_rate("internal strchrnul():\t", total_size, cost_time_internal);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: ramspeed_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct ramspeed_s ramspeed;

  parse_commandline(argc, argv, &ramspeed);

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_MEMCPY))
    {
      memcpy_speed_test(ramspeed.dest, ramspeed.src,
                        ramspeed.size, ramspeed.repeat_num,
                        ramspeed.irq_disable);
    }

  if (ramspeed.test_mask & TEST_MEMSET)
    {
      memset_speed_test(ramspeed.dest, ramspeed.value,
                        ramspeed.size, ramspeed.repeat_num,
                        ramspeed.irq_disable);
    }

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_MEMMOVE))
    {
      memmove_speed_test(ramspeed.dest, ramspeed.src,
                         ramspeed.size, ramspeed.repeat_num,
                         ramspeed.irq_disable);
    }

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_MEMCMP))
    {
      /* Fill both buffers with same data for equal-path benchmark */

      fill_string(ramspeed.dest, ramspeed.size);
      memcpy((FAR void *)ramspeed.src, ramspeed.dest, ramspeed.size);
      memcmp_speed_test(ramspeed.dest, ramspeed.src,
                        ramspeed.size, ramspeed.repeat_num,
                        ramspeed.irq_disable);
    }

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_MEMCHR))
    {
      /* Fill with non-0xff data so search scans full buffer */

      fill_string((FAR void *)ramspeed.src, ramspeed.size);
      memchr_speed_test(ramspeed.src, ramspeed.size,
                        ramspeed.repeat_num, ramspeed.irq_disable);
    }

  if (ramspeed.test_mask & TEST_STRLEN)
    {
      strlen_speed_test(ramspeed.dest, ramspeed.size,
                        ramspeed.repeat_num, ramspeed.irq_disable);
    }

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_STRCMP))
    {
      strcmp_speed_test(ramspeed.dest, (FAR void *)ramspeed.src,
                       ramspeed.size, ramspeed.repeat_num,
                       ramspeed.irq_disable);
    }

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_STRCPY))
    {
      strcpy_speed_test(ramspeed.dest, (FAR void *)ramspeed.src,
                        ramspeed.size, ramspeed.repeat_num,
                        ramspeed.irq_disable);
    }

  if (ramspeed.test_mask & TEST_STRCHR)
    {
      strchr_speed_test(ramspeed.dest, ramspeed.size,
                        ramspeed.repeat_num, ramspeed.irq_disable);
    }

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_STRNCMP))
    {
      strncmp_speed_test(ramspeed.dest, (FAR void *)ramspeed.src,
                         ramspeed.size, ramspeed.repeat_num,
                         ramspeed.irq_disable);
    }

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_STRNCPY))
    {
      strncpy_speed_test(ramspeed.dest, (FAR void *)ramspeed.src,
                         ramspeed.size, ramspeed.repeat_num,
                         ramspeed.irq_disable);
    }

  if (ramspeed.test_mask & TEST_STRNLEN)
    {
      strnlen_speed_test(ramspeed.dest, ramspeed.size,
                         ramspeed.repeat_num, ramspeed.irq_disable);
    }

  if (ramspeed.src != NULL && (ramspeed.test_mask & TEST_STPCPY))
    {
      stpcpy_speed_test(ramspeed.dest, (FAR void *)ramspeed.src,
                        ramspeed.size, ramspeed.repeat_num,
                        ramspeed.irq_disable);
    }

  if (ramspeed.test_mask & TEST_STRRCHR)
    {
      strrchr_speed_test(ramspeed.dest, ramspeed.size,
                         ramspeed.repeat_num, ramspeed.irq_disable);
    }

  if (ramspeed.test_mask & TEST_STRCHRNUL)
    {
      strchrnul_speed_test(ramspeed.dest, ramspeed.size,
                           ramspeed.repeat_num, ramspeed.irq_disable);
    }

  /* Check if alloc from heap? */

  if (ramspeed.allocate_rw_address)
    {
      free(ramspeed.dest);
      free((void *)ramspeed.src);
    }

  return EXIT_SUCCESS;
}
