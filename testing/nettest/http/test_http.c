/****************************************************************************
 * apps/testing/nettest/http/test_http.c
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

#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <cmocka.h>

#include "test_http.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest http_tests[] =
    {
      cmocka_unit_test(test_webclient_request),
      cmocka_unit_test(test_webclient_response),
      cmocka_unit_test(test_webclient_redirect),
      cmocka_unit_test(test_webclient_longline),
      cmocka_unit_test(test_webclient_sink_error),
      cmocka_unit_test(test_webclient_host),
      cmocka_unit_test(test_webclient_proxy),
    };

  return cmocka_run_group_tests(http_tests, NULL, NULL);
}
