/****************************************************************************
 * apps/system/uorb/sensor/gyro.c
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

#include <sensor/gyro.h>

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#ifdef CONFIG_UORB_FORMAT
static const char sensor_gyro_format[] =
  "timestamp:%" PRIu64 ",x:%" SENSOR_DATA_FMT ",y:%" SENSOR_DATA_FMT ","
  "z:%" SENSOR_DATA_FMT ",temperature:%" SENSOR_DATA_FMT ","
  "status:%" PRId32;
static const char sensor_gyro_uncal_format[] =
  "timestamp:%" PRIu64 ",x:%" SENSOR_DATA_FMT ",y:%" SENSOR_DATA_FMT ","
  "z:%" SENSOR_DATA_FMT ",x_bias:%" SENSOR_DATA_FMT ","
  "y_bias:%" SENSOR_DATA_FMT ","
  "z_bias:%" SENSOR_DATA_FMT ",temperature:%" SENSOR_DATA_FMT ","
  "status:%" PRId32;
#endif

/****************************************************************************
 * Public Data
 ****************************************************************************/

ORB_DEFINE(sensor_gyro, struct sensor_gyro, sensor_gyro_format);
ORB_DEFINE(sensor_gyro_uncal, struct sensor_gyro_uncal,
           sensor_gyro_uncal_format);
