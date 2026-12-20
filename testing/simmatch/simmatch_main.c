/****************************************************************************
 * apps/testing/simmatch/simmatch_main.c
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
#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "mlearning/simmatch.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define EPSILON 1e-5f

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static bool near_f(float a, float b)
{
  return fabsf(a - b) <= EPSILON;
}

static int check_case(const char *name, bool cond)
{
  if (!cond)
    {
      printf("FAIL: %s\n", name);
      return 1;
    }

  printf("PASS: %s\n", name);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, char *argv[])
{
  int failures = 0;

  const float a[3] =
    {
      1.0f, 2.0f, 3.0f
    };

  const float neg_a[3] =
    {
      -1.0f, -2.0f, -3.0f
    };

  const float ortho_x[3] =
    {
      1.0f, 0.0f, 0.0f
    };

  const float ortho_y[3] =
    {
      0.0f, 1.0f, 0.0f
    };

  const float zero[3] =
    {
      0.0f, 0.0f, 0.0f
    };

  /* 4 enrollment samples clustered near (1, 1, 0) */

  const float enroll[4 * 3] =
    {
      1.0f, 0.9f, 0.0f,
      1.0f, 1.1f, 0.0f,
      0.9f, 1.0f, 0.0f,
      1.1f, 1.0f, 0.0f
    };

  const float near_query[3] =
    {
      1.0f, 1.0f, 0.05f
    };

  const float far_query[3] =
    {
      0.0f, 0.0f, 1.0f
    };

  float tmpl[3];
  float scratch[3];
  float norm_sq;
  int ret;

  /* Cosine similarity tests */

  failures += check_case("cosine identical",
                         near_f(simmatch_cosine(a, a, 3), 1.0f));
  failures += check_case("cosine opposite",
                         near_f(simmatch_cosine(a, neg_a, 3), -1.0f));
  failures += check_case("cosine orthogonal",
                         near_f(simmatch_cosine(ortho_x, ortho_y, 3), 0.0f));
  failures += check_case("cosine zero vector",
                         near_f(simmatch_cosine(a, zero, 3), 0.0f));
  failures += check_case("cosine NULL/zero dim",
                         near_f(simmatch_cosine(NULL, a, 3), 0.0f) &&
                         near_f(simmatch_cosine(a, a, 0), 0.0f));

  /* Centroid tests */

  ret = simmatch_centroid(enroll, 4, 3, tmpl);
  norm_sq = tmpl[0] * tmpl[0] + tmpl[1] * tmpl[1] + tmpl[2] * tmpl[2];
  failures += check_case("centroid valid + unit norm",
                         ret == 0 && near_f(norm_sq, 1.0f) &&
                         near_f(tmpl[0], tmpl[1]) && near_f(tmpl[2], 0.0f));

  failures += check_case("centroid invalid args",
                         simmatch_centroid(NULL, 4, 3, scratch) == -EINVAL &&
                         simmatch_centroid(enroll, 0, 3, scratch) ==
                         -EINVAL &&
                         simmatch_centroid(enroll, 4, 0, scratch) ==
                         -EINVAL &&
                         simmatch_centroid(zero, 1, 3, scratch) == -EINVAL);

  /* Threshold matching tests */

  failures += check_case("match near query",
                         simmatch_match(tmpl, near_query, 3, 0.95f));
  failures += check_case("reject far query",
                         !simmatch_match(tmpl, far_query, 3, 0.5f));
  failures += check_case("match exact threshold",
                         simmatch_match(ortho_x, ortho_x, 3, 1.0f));
  failures += check_case("match invalid args",
                         !simmatch_match(NULL, near_query, 3, 0.5f) &&
                         !simmatch_match(tmpl, near_query, 0, 0.5f));

  if (failures == 0)
    {
      printf("simmatch_test: ALL TESTS PASSED\n");
      return 0;
    }

  printf("simmatch_test: %d TEST(S) FAILED\n", failures);
  return 1;
}
