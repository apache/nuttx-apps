/****************************************************************************
 * apps/mlearning/simmatch/simmatch.c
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

#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>

#include "mlearning/simmatch.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

float simmatch_cosine(const float *a, const float *b, size_t n)
{
  float dot = 0.0f;
  float norm_a = 0.0f;
  float norm_b = 0.0f;
  float denom;
  float sim;
  size_t i;

  if (a == NULL || b == NULL || n == 0)
    {
      return 0.0f;
    }

  for (i = 0; i < n; i++)
    {
      dot += a[i] * b[i];
      norm_a += a[i] * a[i];
      norm_b += b[i] * b[i];
    }

  if (norm_a <= 0.0f || norm_b <= 0.0f)
    {
      return 0.0f;
    }

  denom = sqrtf(norm_a) * sqrtf(norm_b);
  if (denom <= 0.0f)
    {
      return 0.0f;
    }

  sim = dot / denom;
  if (sim > 1.0f)
    {
      sim = 1.0f;
    }
  else if (sim < -1.0f)
    {
      sim = -1.0f;
    }

  return sim;
}

int simmatch_centroid(const float *samples, size_t count, size_t dim,
                      float *out)
{
  float norm_sq = 0.0f;
  float inv_count;
  float inv_norm;
  size_t i;
  size_t j;

  if (samples == NULL || out == NULL || count == 0 || dim == 0)
    {
      return -EINVAL;
    }

  for (j = 0; j < dim; j++)
    {
      out[j] = 0.0f;
    }

  for (i = 0; i < count; i++)
    {
      const float *vec = samples + (i * dim);

      for (j = 0; j < dim; j++)
        {
          out[j] += vec[j];
        }
    }

  inv_count = 1.0f / (float)count;
  for (j = 0; j < dim; j++)
    {
      out[j] *= inv_count;
      norm_sq += out[j] * out[j];
    }

  if (norm_sq <= 0.0f)
    {
      return -EINVAL;
    }

  inv_norm = 1.0f / sqrtf(norm_sq);
  for (j = 0; j < dim; j++)
    {
      out[j] *= inv_norm;
    }

  return 0;
}

bool simmatch_match(const float *tmpl, const float *x, size_t dim,
                    float threshold)
{
  if (tmpl == NULL || x == NULL || dim == 0)
    {
      return false;
    }

  return simmatch_cosine(tmpl, x, dim) >= threshold;
}
