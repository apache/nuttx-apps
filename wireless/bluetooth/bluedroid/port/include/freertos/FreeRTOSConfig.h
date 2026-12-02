/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/freertos/FreeRTOSConfig.h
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

/* Ticks are milliseconds; priorities 0 to 24, mapped onto NuttX's around
 * CONFIG_BLUEDROID_PRIORITY by the port.
 */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_FREERTOSCONFIG_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_FREERTOSCONFIG_H

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define configTICK_RATE_HZ        1000
#define configMAX_PRIORITIES      25
#define configMAX_TASK_NAME_LEN   16

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_FREERTOSCONFIG_H */
