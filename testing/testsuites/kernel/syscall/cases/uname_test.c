/****************************************************************************
 * apps/testing/testsuites/kernel/syscall/cases/uname_test.c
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
#include <string.h>
#include <sys/utsname.h>
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>
#include <nuttx/version.h>
#include "SyscallTest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The machine name that Linux gives for the same CPU */

#ifdef CONFIG_ARCH_ARM64
#  define UNAME_MACHINE "aarch64"
#elif defined(CONFIG_ARCH_RV64)
#  define UNAME_MACHINE "riscv64"
#elif defined(CONFIG_ARCH_RV32)
#  define UNAME_MACHINE "riscv32"
#elif defined(CONFIG_ARCH_X86_64)
#  define UNAME_MACHINE "x86_64"
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_syscall_uname01
 ****************************************************************************/

void test_nuttx_syscall_uname01(FAR void **state)
{
  struct utsname name;

  assert_int_equal(uname(&name), 0);
  assert_string_equal(name.sysname, "NuttX");
  assert_string_equal(name.release, CONFIG_VERSION_STRING);
#ifdef UNAME_MACHINE
  assert_string_equal(name.machine, UNAME_MACHINE);
#else
  assert_true(strlen(name.machine) > 0);
#endif
}
