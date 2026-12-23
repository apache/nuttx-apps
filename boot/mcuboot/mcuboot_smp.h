/****************************************************************************
 * apps/boot/mcuboot/mcuboot_smp.h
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

#ifndef __APPS_BOOT_MCUBOOT_MCUBOOT_SMP_H
#define __APPS_BOOT_MCUBOOT_MCUBOOT_SMP_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: mcuboot_smp
 *
 * Description:
 *   Serve SMP (MCUmgr) requests on the console until Ctrl-C, until no
 *   input arrives for CONFIG_MCUBOOT_COMMAND_SMP_IDLE seconds, or until the
 *   console closes.
 *
 * Returned Value:
 *   Zero on success, a negated errno value on failure.
 *
 ****************************************************************************/

int mcuboot_smp(void);

#endif /* __APPS_BOOT_MCUBOOT_MCUBOOT_SMP_H */
