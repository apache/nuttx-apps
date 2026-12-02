/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/include/bluedroid_hci.h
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

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_BLUEDROID_HCI_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_BLUEDROID_HCI_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdint.h>

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* The controller's answer to HCI Read Local Version Information */

struct bluedroid_hci_version_s
{
  uint8_t  hci_version;
  uint16_t hci_revision;
  uint8_t  lmp_version;
  uint16_t manufacturer;
  uint16_t lmp_subversion;
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: bluedroid_hci_attach
 *
 * Description:
 *   Open the controller's H4 device and give it to the stack as its HCI
 *   transport (esp_bluedroid_attach_hci_driver()).  To be called before
 *   esp_bluedroid_init().  A terminal is put in raw mode; its speed and
 *   flow control are left as they are.  The device is locked (flock()):
 *   while one program has it, another gets -EBUSY.
 *
 * Input Parameters:
 *   devpath - The device, or NULL for CONFIG_BLUEDROID_HCI_DEVICE.
 *
 * Returned Value:
 *   Zero on success; a negated errno value on failure.
 *
 ****************************************************************************/

int bluedroid_hci_attach(FAR const char *devpath);

/****************************************************************************
 * Name: bluedroid_hci_detach
 *
 * Description:
 *   Take the transport back from the stack and close the device.  To be
 *   called after esp_bluedroid_deinit().
 *
 ****************************************************************************/

void bluedroid_hci_detach(void);

/****************************************************************************
 * Name: bluedroid_hci_version
 *
 * Description:
 *   Give the controller's version, as it answered HCI Read Local Version
 *   Information when the stack started (esp_bluedroid_enable()).
 *
 * Returned Value:
 *   Zero on success; -ENODATA if the controller has not answered yet.
 *
 ****************************************************************************/

int bluedroid_hci_version(FAR struct bluedroid_hci_version_s *version);

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_BLUEDROID_HCI_H */
