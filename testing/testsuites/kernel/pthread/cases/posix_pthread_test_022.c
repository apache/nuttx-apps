/****************************************************************************
 * apps/testing/testsuites/kernel/pthread/cases/posix_pthread_test_022.c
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

#include "PthreadTest.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#ifdef CONFIG_PTHREAD_SPINLOCKS

/****************************************************************************
 * Name: test_nuttx_pthread_spin
 *
 * Description:
 *   Initialize a spin lock with 'pshared', then lock it, try it (EBUSY),
 *   unlock it and destroy it.
 *
 ****************************************************************************/

static void test_nuttx_pthread_spin(int pshared)
{
  pthread_spinlock_t lock;

  syslog(LOG_INFO, "pthread_spin_init(&lock, %d)\n", pshared);
  assert_int_equal(pthread_spin_init(&lock, pshared), 0);
  assert_int_equal(pthread_spin_lock(&lock), 0);
  assert_int_equal(pthread_spin_trylock(&lock), EBUSY);
  assert_int_equal(pthread_spin_unlock(&lock), 0);
  assert_int_equal(pthread_spin_trylock(&lock), 0);
  assert_int_equal(pthread_spin_unlock(&lock), 0);
  assert_int_equal(pthread_spin_destroy(&lock), 0);
}

#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_pthread_test22
 *
 * Description:
 *   pthread_spin_init() with PTHREAD_PROCESS_PRIVATE, with
 *   PTHREAD_PROCESS_SHARED and with 0, the value of PTHREAD_PROCESS_PRIVATE
 *   in glibc that programs written for Linux often give.
 *
 ****************************************************************************/

void test_nuttx_pthread_test22(FAR void **state)
{
#ifdef CONFIG_PTHREAD_SPINLOCKS
  test_nuttx_pthread_spin(PTHREAD_PROCESS_PRIVATE);
  test_nuttx_pthread_spin(PTHREAD_PROCESS_SHARED);
  test_nuttx_pthread_spin(0);
#else
  skip();
#endif
}
