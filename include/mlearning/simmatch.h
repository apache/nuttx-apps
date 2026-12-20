/****************************************************************************
 * apps/include/mlearning/simmatch.h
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

#ifndef __APPS_INCLUDE_MLEARNING_SIMMATCH_H
#define __APPS_INCLUDE_MLEARNING_SIMMATCH_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdbool.h>
#include <stddef.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

#ifdef __cplusplus
extern "C"
{
#endif

/* Compute cosine similarity between two float vectors of length n.
 * Returns 0.0f if either pointer is NULL, n is 0, or a vector has zero norm.
 */

float simmatch_cosine(const float *a, const float *b, size_t n);

/* Average count enrollment vectors (each of length dim, laid out
 * contiguously in samples) and L2-normalize the result into out.
 * Returns 0 on success or -EINVAL on invalid arguments / zero-norm centroid.
 */

int simmatch_centroid(const float *samples, size_t count, size_t dim,
                      float *out);

/* Return true if cosine similarity between tmpl and x is >= threshold. */

bool simmatch_match(const float *tmpl, const float *x, size_t dim,
                    float threshold);

#ifdef __cplusplus
}
#endif

#endif /* __APPS_INCLUDE_MLEARNING_SIMMATCH_H */
