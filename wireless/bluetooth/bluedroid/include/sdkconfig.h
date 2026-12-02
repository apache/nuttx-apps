/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/include/sdkconfig.h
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

/* ESP-IDF generates sdkconfig.h from its Kconfig.  Here the options of
 * the Bluetooth stack are derived from NuttX's CONFIG_BLUEDROID_*, with
 * the values ESP-IDF's Kconfig gives them for a host-only build (no
 * controller in the chip).  Options that are not defined take the
 * defaults of bt_user_config.h and bluedroid_user_config.h.
 */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_SDKCONFIG_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_SDKCONFIG_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The host alone; the controller is reached through
 * CONFIG_BLUEDROID_HCI_DEVICE.  The vendor-specific commands of
 * Espressif's controllers (coexistence, encryption key size) stay off.
 */

#define CONFIG_BT_ENABLED                       1
#define CONFIG_BT_BLUEDROID_ENABLED             1
#define CONFIG_BT_CONTROLLER_DISABLED           1
#define CONFIG_BT_ENC_KEY_SIZE_CTRL_NONE        1

/* Threads: one core, no affinity. */

#define CONFIG_FREERTOS_UNICORE                 1
#define CONFIG_FREERTOS_NUMBER_OF_CORES         1
#define CONFIG_BT_BLUEDROID_PINNED_TO_CORE      0
#define CONFIG_BT_BTC_TASK_STACK_SIZE           3072
#define CONFIG_BT_BTU_TASK_STACK_SIZE           4352

#define CONFIG_BT_ALARM_MAX_NUM                 50
#define CONFIG_BT_ACL_CONNECTIONS               4
#define CONFIG_BT_MAX_DEVICE_NAME_LEN           32

/* Classic Bluetooth */

#ifdef CONFIG_BLUEDROID_CLASSIC
#  define CONFIG_BT_CLASSIC_ENABLED                     1
#  define CONFIG_BT_CLASSIC_MAX_RECONNECT_ON_COLLISION  5
#  define CONFIG_BT_SDP_PAD_LEN                         300
#  define CONFIG_BT_SDP_ATTR_LEN                        300
#endif

#ifdef CONFIG_BLUEDROID_A2DP
#  define CONFIG_BT_A2DP_ENABLE                 1
#  define CONFIG_BT_AVRCP_ENABLED               1
#endif

#ifdef CONFIG_BLUEDROID_HID_HOST
#  define CONFIG_BT_HID_ENABLED                 1
#  define CONFIG_BT_HID_HOST_ENABLED            1
#  define CONFIG_BT_HID_REMOVE_DEVICE_BONDING_ENABLED 1
#endif

/* Bluetooth Low Energy */

#ifdef CONFIG_BLUEDROID_BLE
#  define CONFIG_BT_BLE_ENABLED                 1
#  define CONFIG_BT_MULTI_CONNECTION_ENBALE     1

/* On by default in ESP-IDF, and needed: btc_gap_ble.c uses the vendor
 * event types whatever the option.  It sends no vendor command by itself.
 */

#  define CONFIG_BT_BLE_VENDOR_HCI_EN           1
#endif

#ifdef CONFIG_BLUEDROID_GATTS
#  define CONFIG_BT_GATTS_ENABLE                1
#  define CONFIG_BT_GATT_MAX_SR_PROFILES        8
#  define CONFIG_BT_GATT_MAX_SR_ATTRIBUTES      100
#  define CONFIG_BT_GATTS_SEND_SERVICE_CHANGE_AUTO 1
#  define CONFIG_BT_GATTS_SEND_SERVICE_CHANGE_MODE 0
#endif

#ifdef CONFIG_BLUEDROID_GATTC
#  define CONFIG_BT_GATTC_ENABLE                1
#  define CONFIG_BT_GATTC_MAX_CACHE_CHAR        40
#  define CONFIG_BT_GATTC_NOTIF_REG_MAX         5
#  define CONFIG_BT_GATTC_CONNECT_RETRY_COUNT   3
#  define CONFIG_BT_BLE_ESTAB_LINK_CONN_TOUT    30
#endif

#ifdef CONFIG_BLUEDROID_BLE_SMP
#  define CONFIG_BT_BLE_SMP_ENABLE              1
#  define CONFIG_BT_BLE_SMP_BOND_NVS_FLASH      1
#  define CONFIG_BT_BLE_SMP_HARDENED_REPAIRING  1
#  define CONFIG_BT_BLE_SMP_REMOVE_BOND_ON_PAIR_FAIL_AS_CENTRAL 1
#  define CONFIG_BT_BLE_RPA_SUPPORTED           1
#  define CONFIG_BT_BLE_RPA_TIMEOUT             900
#endif

#ifdef CONFIG_BLUEDROID_BLE_42
#  define CONFIG_BT_BLE_42_FEATURES_SUPPORTED   1
#  define CONFIG_BT_BLE_42_DTM_TEST_EN          1
#  define CONFIG_BT_BLE_42_ADV_EN               1
#  define CONFIG_BT_BLE_42_SCAN_EN              1
#endif

#ifdef CONFIG_BLUEDROID_BLE_50
#  define CONFIG_BT_BLE_50_FEATURES_SUPPORTED   1
#  define CONFIG_BT_BLE_50_EXTEND_ADV_EN        1
#  define CONFIG_BT_BLE_50_PERIODIC_ADV_EN      1
#  define CONFIG_BT_BLE_50_EXTEND_SCAN_EN       1
#  define CONFIG_BT_BLE_50_EXTEND_SYNC_EN       1
#  define CONFIG_BT_BLE_50_DTM_TEST_EN          1
#  define CONFIG_BT_BLE_FEAT_CREATE_SYNC_RETRY_MAX 3
#endif

/* Security Manager, with TinyCrypt (crypto/tinycrypt) */

#ifdef CONFIG_BLUEDROID_SMP
#  define CONFIG_BT_SMP_ENABLE                  1
#  define CONFIG_BT_SMP_MAX_BONDS               15
#  define CONFIG_BT_SMP_CRYPTO_STACK_TINYCRYPT   1
#endif

/* The API headers (esp_gap_ble_api.h and others) test the features with
 * "#if (X == TRUE)", often before common/bt_target.h, which defines X, is
 * included, and some options with "#if CONFIG_X".  ESP-IDF's C library
 * does not define TRUE, so such a test passes there whatever X, and
 * ESP-IDF's compiler flags allow undefined names in #if.  NuttX's
 * <sys/types.h> defines TRUE and NuttX builds with -Wundef: the features
 * are defined here as bt_target.h defines them (the same text, so that its
 * definitions repeat these), and the options that are off as 0 (which
 * bluedroid_user_config.h takes as their value).  Applications can then
 * include the API headers as they are.
 */

#ifdef CONFIG_BLUEDROID_BLE
#  define BLE_INCLUDED                          TRUE
#  define BLE_VENDOR_HCI_EN                     TRUE
#else
#  define BLE_INCLUDED                          FALSE
#  define BLE_VENDOR_HCI_EN                     FALSE
#endif

#ifdef CONFIG_BLUEDROID_SMP
#  define SMP_INCLUDED                          TRUE
#else
#  define SMP_INCLUDED                          FALSE
#endif

#ifdef CONFIG_BLUEDROID_BLE_42
#  define BLE_42_FEATURE_SUPPORT                TRUE
#else
#  define BLE_42_FEATURE_SUPPORT                FALSE
#endif

#ifdef CONFIG_BLUEDROID_BLE_50
#  define BLE_50_FEATURE_SUPPORT                TRUE
#  define BLE_50_EXTEND_ADV_EN                  TRUE
#else
#  define BLE_50_FEATURE_SUPPORT                FALSE
#  define BLE_50_EXTEND_ADV_EN                  FALSE
#  define CONFIG_BT_BLE_50_FEATURES_SUPPORTED   0
#endif

/* LE features that are not offered here */

#define BLE_FEAT_ADV_MONITOR                    FALSE
#define BLE_FEAT_CONN_SUBRATING                 FALSE
#define BLE_FEAT_CTE_EN                         FALSE
#define BLE_FEAT_DBAF                           FALSE
#define BLE_FEAT_FRAME_SPACE_UPDATE             FALSE
#define BLE_FEAT_ISO_60_EN                      FALSE
#define BLE_FEAT_ISO_BIG_BROADCASTER_EN         FALSE
#define BLE_FEAT_ISO_BIG_SYNCER_EN              FALSE
#define BLE_FEAT_ISO_CIG_CENTRAL_EN             FALSE
#define BLE_FEAT_ISO_CIG_EN                     FALSE
#define BLE_FEAT_ISO_CIG_PERIPHERAL_EN          FALSE
#define BLE_FEAT_LE_UTP                         FALSE
#define BLE_FEAT_LL_EXT_FEAT                    FALSE
#define BLE_FEAT_PERIODIC_ADV_SYNC_TRANSFER     FALSE
#define BLE_FEAT_POWER_CONTROL_EN               FALSE
#define BLE_FEAT_SHORTER_CONN_INTERVALS         FALSE
#define BT_BLE_FEAT_CHANNEL_SOUNDING            FALSE
#define BT_BLE_FEAT_CS_SECURITY_REQUIREMENTS    FALSE
#define BT_BLE_FEAT_PAWR_EN                     FALSE

#define CONFIG_BT_BLE_HIGH_DUTY_ADV_INTERVAL    0
#define CONFIG_BT_BLE_FEAT_ADV_CODING_SELECTION 0
#define CONFIG_BT_BLE_FEAT_CREATE_SYNC_ENH      0
#define CONFIG_BT_BLE_FEAT_CTE_EN               0
#define CONFIG_BT_BLE_FEAT_PAWR_EN              0
#define CONFIG_BT_BLE_FEAT_PERIODIC_ADV_ENH     0
#define CONFIG_BT_BLE_PERIPH_PSEUDO_ADDR_BOND   0

/* One trace level for every layer */

#define CONFIG_BT_LOG_HCI_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_BTM_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_L2CAP_TRACE_LEVEL         CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_RFCOMM_TRACE_LEVEL        CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_SDP_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_GAP_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_BNEP_TRACE_LEVEL          CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_PAN_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_A2D_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_AVDT_TRACE_LEVEL          CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_AVCT_TRACE_LEVEL          CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_AVRC_TRACE_LEVEL          CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_MCA_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_HID_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_APPL_TRACE_LEVEL          CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_GATT_TRACE_LEVEL          CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_SMP_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_BTIF_TRACE_LEVEL          CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_BTC_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_OSI_TRACE_LEVEL           CONFIG_BLUEDROID_TRACE_LEVEL
#define CONFIG_BT_LOG_BLUFI_TRACE_LEVEL         CONFIG_BLUEDROID_TRACE_LEVEL

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_SDKCONFIG_H */
