/****************************************************************************
 * apps/testing/testsuites/kernel/mm/cases/mm_test_013.c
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
#include <nuttx/compiler.h>

#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

#include "MmTest.h"

#if defined(CONFIG_MM_UBSAN) && !defined(CONFIG_MM_UBSAN_DUMMY)

#include "ubsan.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_TYPE_NAME_LEN 16

#define TEST_LOCATION \
  { .file_name = "mm_test_013.c", .line = 42, .column = 7 }

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* The kernel header declares type_name as a one-byte array; use a larger
 * local descriptor so string initialization does not overflow under -Werror.
 */

struct test_type_desc_s
{
  uint16_t type_kind;
  uint16_t type_info;
  char     type_name[TEST_TYPE_NAME_LEN];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct test_type_desc_s g_desc_int_signed =
{
  TYPE_KIND_INT, 1 | (5 << 1), "int"
};

static struct test_type_desc_s g_desc_int_unsigned =
{
  TYPE_KIND_INT, 0 | (5 << 1), "unsigned int"
};

static struct test_type_desc_s g_desc_int128_signed =
{
  TYPE_KIND_INT, 1 | (7 << 1), "signed 128"
};

static struct test_type_desc_s g_desc_int128_unsigned =
{
  TYPE_KIND_INT, 0 | (7 << 1), "unsigned 128"
};

static struct out_of_bounds_data g_oob_signed =
{
  .location   = TEST_LOCATION,
  .array_type = (FAR struct type_descriptor *)&g_desc_int_signed,
  .index_type = (FAR struct type_descriptor *)&g_desc_int_signed
};

static struct out_of_bounds_data g_oob_unsigned =
{
  .location   = TEST_LOCATION,
  .array_type = (FAR struct type_descriptor *)&g_desc_int_unsigned,
  .index_type = (FAR struct type_descriptor *)&g_desc_int_unsigned
};

static struct out_of_bounds_data g_oob_signed128 =
{
  .location   = TEST_LOCATION,
  .array_type = (FAR struct type_descriptor *)&g_desc_int128_signed,
  .index_type = (FAR struct type_descriptor *)&g_desc_int128_signed
};

static struct out_of_bounds_data g_oob_unsigned128 =
{
  .location   = TEST_LOCATION,
  .array_type = (FAR struct type_descriptor *)&g_desc_int128_unsigned,
  .index_type = (FAR struct type_descriptor *)&g_desc_int128_unsigned
};

static struct shift_out_of_bounds_data g_shift =
{
  .location = TEST_LOCATION,
  .lhs_type = (FAR struct type_descriptor *)&g_desc_int_signed,
  .rhs_type = (FAR struct type_descriptor *)&g_desc_int_signed
};

static struct overflow_data g_overflow =
{
  .location = TEST_LOCATION,
  .type     = (FAR struct type_descriptor *)&g_desc_int_signed
};

static struct alignment_assumption_data g_align =
{
  .location            = TEST_LOCATION,
  .assumption_location = TEST_LOCATION,
  .type                = (FAR struct type_descriptor *)&g_desc_int_signed
};

static struct type_mismatch_data g_mismatch =
{
  .location        = TEST_LOCATION,
  .type            = (FAR struct type_descriptor *)&g_desc_int_signed,
  .alignment       = 8,
  .type_check_kind = 0
};

static struct type_mismatch_data_v1 g_mismatch_v1 =
{
  .location        = TEST_LOCATION,
  .type            = (FAR struct type_descriptor *)&g_desc_int_signed,
  .log_alignment   = 3,
  .type_check_kind = 0
};

static struct type_mismatch_data_v1 g_mismatch_v1_1 =
{
  .location        = TEST_LOCATION,
  .type            = (FAR struct type_descriptor *)&g_desc_int_signed,
  .log_alignment   = 0,
  .type_check_kind = 0
};

static struct nonnull_arg_data g_nonnull =
{
  .location      = TEST_LOCATION,
  .attr_location = TEST_LOCATION,
  .arg_index     = 0
};

static int64_t  g_value_signed128   = -7;
static uint64_t g_value_unsigned128 = 9;

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/* The kernel header only declares the data structures; declare the runtime
 * entry points here so the test can drive every handler directly.
 */

void __ubsan_handle_out_of_bounds(FAR void *data, FAR void *index);
void __ubsan_handle_shift_out_of_bounds(FAR void *data, FAR void *lhs,
                                        FAR void *rhs);
void __ubsan_handle_divrem_overflow(FAR void *data, FAR void *lhs,
                                    FAR void *rhs);
void __ubsan_handle_alignment_assumption(FAR void *data, uintptr_t ptr,
                                         uintptr_t align, uintptr_t offset);
void __ubsan_handle_type_mismatch(FAR void *data, FAR void *ptr);
void __ubsan_handle_type_mismatch_v1(FAR void *data, FAR void *ptr);
void __ubsan_handle_nonnull_arg(FAR void *data);
void __ubsan_handle_add_overflow(FAR void *data, FAR void *lhs,
                                 FAR void *rhs);
void __ubsan_handle_sub_overflow(FAR void *data, FAR void *lhs,
                                 FAR void *rhs);
void __ubsan_handle_mul_overflow(FAR void *data, FAR void *lhs,
                                 FAR void *rhs);
void __ubsan_handle_load_invalid_value(FAR void *data, FAR void *ptr);
void __ubsan_handle_negate_overflow(FAR void *data, FAR void *ptr);
void __ubsan_handle_pointer_overflow(FAR void *data, FAR void *ptr,
                                     FAR void *result);
void __ubsan_handle_invalid_builtin(FAR void *data);
void __ubsan_handle_dynamic_type_cache_miss(FAR void *data, FAR void *ptr,
                                           FAR void *hash);
void __ubsan_handle_vla_bound_not_positive(FAR void *data, FAR void *bound);
void __ubsan_handle_nonnull_return_v1(FAR void *data, FAR void *loc);

/****************************************************************************
 * Name: test_nuttx_mm13
 ****************************************************************************/

void test_nuttx_mm13(FAR void **state)
{
  (void)state;

  /* out_of_bounds: inline signed and unsigned indexes, then the non-inline
   * 128-bit paths.
   */

  __ubsan_handle_out_of_bounds(&g_oob_signed, (FAR void *)(intptr_t)-1);
  __ubsan_handle_out_of_bounds(&g_oob_unsigned, (FAR void *)(uintptr_t)3);
  __ubsan_handle_out_of_bounds(&g_oob_signed128, &g_value_signed128);
  __ubsan_handle_out_of_bounds(&g_oob_unsigned128, &g_value_unsigned128);

  /* shift_out_of_bounds: negative exponent, exponent too large, negative
   * left operand, and an unrepresentable positive shift.
   */

  __ubsan_handle_shift_out_of_bounds(&g_shift, (FAR void *)4,
                                     (FAR void *)(intptr_t)-1);
  __ubsan_handle_shift_out_of_bounds(&g_shift, (FAR void *)4,
                                     (FAR void *)(uintptr_t)40);
  __ubsan_handle_shift_out_of_bounds(&g_shift, (FAR void *)(intptr_t)-2,
                                     (FAR void *)1);
  __ubsan_handle_shift_out_of_bounds(&g_shift, (FAR void *)4,
                                     (FAR void *)1);

  /* divrem_overflow: signed division by -1, division by zero, and the
   * unsigned divisor path.
   */

  __ubsan_handle_divrem_overflow(&g_overflow, (FAR void *)1,
                                 (FAR void *)(intptr_t)-1);
  __ubsan_handle_divrem_overflow(&g_overflow, (FAR void *)1,
                                 (FAR void *)0);

  g_overflow.type = (FAR struct type_descriptor *)&g_desc_int_unsigned;
  __ubsan_handle_divrem_overflow(&g_overflow, (FAR void *)1,
                                 (FAR void *)(uintptr_t)-1);
  g_overflow.type = (FAR struct type_descriptor *)&g_desc_int_signed;

  /* alignment_assumption: with and without an offset, aligned and
   * misaligned pointers.
   */

  __ubsan_handle_alignment_assumption(&g_align, 0, 8, 0);
  __ubsan_handle_alignment_assumption(&g_align, 3, 8, 0);
  __ubsan_handle_alignment_assumption(&g_align, 3, 8, 3);
  __ubsan_handle_alignment_assumption(&g_align, 11, 8, 3);

  /* type_mismatch: null pointer, misaligned pointer, object size mismatch;
   * then the v1 encoding with both log_alignment values.
   */

  __ubsan_handle_type_mismatch(&g_mismatch, NULL);
  __ubsan_handle_type_mismatch(&g_mismatch, (FAR void *)3);
  __ubsan_handle_type_mismatch(&g_mismatch, (FAR void *)8);

  __ubsan_handle_type_mismatch_v1(&g_mismatch_v1, NULL);
  __ubsan_handle_type_mismatch_v1(&g_mismatch_v1, (FAR void *)3);
  __ubsan_handle_type_mismatch_v1(&g_mismatch_v1, (FAR void *)8);
  __ubsan_handle_type_mismatch_v1(&g_mismatch_v1_1, (FAR void *)1);

  /* The remaining handlers share ubsan_prologue_epilogue(). */

  __ubsan_handle_nonnull_arg(&g_nonnull);
  __ubsan_handle_add_overflow(&g_overflow, (FAR void *)1, (FAR void *)1);
  __ubsan_handle_sub_overflow(&g_overflow, (FAR void *)1, (FAR void *)1);
  __ubsan_handle_mul_overflow(&g_overflow, (FAR void *)1, (FAR void *)1);
  __ubsan_handle_load_invalid_value(&g_overflow, (FAR void *)1);
  __ubsan_handle_negate_overflow(&g_overflow, (FAR void *)1);
  __ubsan_handle_pointer_overflow(&g_overflow, (FAR void *)1,
                                  (FAR void *)2);
  __ubsan_handle_invalid_builtin(&g_overflow);
  __ubsan_handle_dynamic_type_cache_miss(&g_overflow, (FAR void *)1,
                                         (FAR void *)2);
  __ubsan_handle_vla_bound_not_positive(&g_overflow, (FAR void *)1);
  __ubsan_handle_nonnull_return_v1(&g_overflow, (FAR void *)1);

  /* __ubsan_handle_builtin_unreachable() is not called: it panics. */
}

#else

/****************************************************************************
 * Name: test_nuttx_mm13
 ****************************************************************************/

void test_nuttx_mm13(FAR void **state)
{
  (void)state;
}

#endif
