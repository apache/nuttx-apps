/****************************************************************************
 * apps/testing/mm/iob/iob_refs.h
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

#ifndef __APPS_TESTING_MM_IOB_IOB_REFS_H
#define __APPS_TESTING_MM_IOB_IOB_REFS_H

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: test_iob_refs
 *
 * Description:
 *   Exercise shared ownership of I/O buffers: the holder count, the three
 *   answers iob_ref() can give, the two degrees of unsharing, and the one
 *   queue slot a buffer has however many holders it gained.
 *
 *   Every case is written to hold under CONFIG_IOB_EXTRA_HEADS == 0 as well
 *   as > 0.  What the extra header pool changes is only which of iob_ref()'s
 *   answers a holder gets, and no case asserts that choice: a holder must
 *   not be able to tell a head over a shared payload from a copy of it.
 *
 * Returned Value:
 *   Zero on success, a negative value on the first failing case.
 *
 ****************************************************************************/

int test_iob_refs(void);

#endif /* __APPS_TESTING_MM_IOB_IOB_REFS_H */
