############################################################################
# apps/wireless/bluetooth/bluedroid/Makefile
#
# SPDX-License-Identifier: Apache-2.0
#
# Licensed to the Apache Software Foundation (ASF) under one or more
# contributor license agreements.  See the NOTICE file distributed with
# this work for additional information regarding copyright ownership.  The
# ASF licenses this file to you under the Apache License, Version 2.0 (the
# "License"); you may not use this file except in compliance with the
# License.  You may obtain a copy of the License at
#
#   http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
# License for the specific language governing permissions and limitations
# under the License.
#
############################################################################

include $(APPDIR)/Make.defs

# The ESP-IDF sources: components/bt/host/bluedroid, components/bt/common
# and components/bt/ble_profiles/common of one commit, fetched without the
# rest of ESP-IDF (a shallow, sparse, blob-less clone), then patched.

BLUEDROID_VERSION := $(patsubst "%",%,$(strip $(CONFIG_BLUEDROID_VERSION)))
BLUEDROID_URL     ?= https://github.com/espressif/esp-idf.git
BLUEDROID_ROOT     = $(APPDIR)$(DELIM)wireless$(DELIM)bluetooth$(DELIM)bluedroid
BLUEDROID_UNPACK   = esp-idf
BLUEDROID_PATCHES  = $(sort $(wildcard $(BLUEDROID_ROOT)$(DELIM)patches$(DELIM)*.patch))

BT     = $(BLUEDROID_UNPACK)/components/bt
HOST   = $(BT)/host/bluedroid
COMMON = $(BT)/common

# The sources ESP-IDF builds for Bluedroid (components/bt/CMakeLists.txt,
# common/CMakeLists.txt and host/bluedroid/CMakeLists.txt), without the
# controller, BluFi (Wi-Fi provisioning), the HCI log extensions and the
# optional LE features that ESP-IDF adds only on request (ISO, CTE, LE
# credit-based channels, EATT, pseudo addresses), and the profiles that
# need ESP-IDF's virtual file system (SPP, the L2CAP API).

HOST_DIRS  = api
HOST_DIRS += bta/ar bta/av bta/dm bta/gatt bta/hd bta/hf_ag bta/hf_client
HOST_DIRS += bta/hh bta/jv bta/pba bta/sdp bta/sys
HOST_DIRS += btc/core
HOST_DIRS += btc/profile/std/a2dp btc/profile/std/avrc btc/profile/std/gap
HOST_DIRS += btc/profile/std/gatt btc/profile/std/hf_ag
HOST_DIRS += btc/profile/std/hf_client btc/profile/std/hid
HOST_DIRS += btc/profile/std/l2cap btc/profile/std/pba btc/profile/std/sdp
HOST_DIRS += btc/profile/std/spp
HOST_DIRS += config device hci main
HOST_DIRS += stack/a2dp stack/avct stack/avdt stack/avrc stack/btm stack/btu
HOST_DIRS += stack/gap stack/gatt stack/goep stack/hcic stack/hid
HOST_DIRS += stack/l2cap stack/obex stack/rfcomm stack/sdp stack/smp

HOST_SKIP  = api/esp_ble_cte_api.c api/esp_ble_iso_api.c
HOST_SKIP += api/esp_ble_l2cap_api.c hci/ble_hci_iso.c
HOST_SKIP += stack/btm/btm_ble_cte.c stack/btm/btm_ble_iso.c
HOST_SKIP += stack/btm/btm_ble_pseudo.c stack/gatt/gatt_eatt.c
HOST_SKIP += stack/l2cap/l2c_ble_ecfc.c stack/l2cap/l2c_ble_le_coc.c
HOST_SKIP += btc/profile/std/l2cap/btc_l2cap.c btc/profile/std/spp/btc_spp.c

BLUEDROID_SRCS  = $(filter-out $(addprefix $(HOST)/,$(HOST_SKIP)), \
                    $(foreach d,$(HOST_DIRS),$(wildcard $(HOST)/$(d)/*.c)))
BLUEDROID_SRCS += $(wildcard $(COMMON)/btc/core/*.c)
BLUEDROID_SRCS += $(wildcard $(COMMON)/osi/*.c)
BLUEDROID_SRCS += $(COMMON)/hci_log/bt_hci_log.c

ifneq ($(CONFIG_BLUEDROID_A2DP),)
BLUEDROID_SBC   = $(wildcard $(HOST)/external/sbc/decoder/srce/*.c)
BLUEDROID_SBC  += $(wildcard $(HOST)/external/sbc/encoder/srce/*.c)
BLUEDROID_SBC  += $(wildcard $(HOST)/external/sbc/plc/*.c)
BLUEDROID_SRCS += $(BLUEDROID_SBC)
endif

CSRCS  = $(BLUEDROID_SRCS)
CSRCS += port/bluedroid_freertos.c
CSRCS += port/bluedroid_timer.c
CSRCS += port/bluedroid_nvs.c
CSRCS += port/bluedroid_log.c
CSRCS += port/bluedroid_hci.c

# Include directories: the package's public ones (include/) and private
# ones (port/include: the FreeRTOS and ESP-IDF headers the stack includes),
# then the stack's own.  Make.defs gives applications include/ and the
# stack's API directory.

BLUEDROID_INCDIRS  = include port/include
BLUEDROID_INCDIRS += $(HOST)/api/include/api
BLUEDROID_INCDIRS += $(addprefix $(HOST)/, \
                       bta/include bta/ar/include bta/av/include \
                       bta/dm/include bta/gatt/include bta/hf_ag/include \
                       bta/hf_client/include bta/hd/include bta/hh/include \
                       bta/jv/include bta/pba/include bta/sdp/include \
                       bta/sys/include device/include hci/include \
                       btc/profile/esp/include btc/profile/std/a2dp/include \
                       btc/profile/std/include btc/include \
                       stack/btm/include stack/gap/include \
                       stack/gatt/include stack/hid/include \
                       stack/l2cap/include stack/sdp/include \
                       stack/smp/include stack/avct/include \
                       stack/avrc/include stack/avdt/include \
                       stack/a2dp/include stack/rfcomm/include \
                       stack/obex/include stack/goep/include \
                       stack/include common/include config/include)
BLUEDROID_INCDIRS += $(addprefix $(COMMON)/, \
                       osi/include api/include/api btc/profile/esp/include \
                       btc/profile/esp/blufi/include hci_log/include \
                       osal/include btc/include include)
BLUEDROID_INCDIRS += $(BT)/ble_profiles/common/include

ifneq ($(CONFIG_BLUEDROID_A2DP),)
BLUEDROID_INCDIRS += $(addprefix $(HOST)/external/sbc/, \
                       decoder/include encoder/include plc/include)
endif

CFLAGS += $(foreach d,$(BLUEDROID_INCDIRS),${INCDIR_PREFIX}$(BLUEDROID_ROOT)$(DELIM)$(d))

# The warnings ESP-IDF turns off for this code (components/bt and
# host/bluedroid CMakeLists.txt), and those NuttX turns on that it was not
# written for.  For the stack's files only, in a flat build (_CFLAGS) and
# in a kernel or module build (_CELFFLAGS).

BLUEDROID_CFLAGS  = -Wno-format -Wno-implicit-fallthrough
BLUEDROID_CFLAGS += -Wno-unused-const-variable -Wno-address-of-packed-member
BLUEDROID_CFLAGS += -Wno-undef -Wno-shadow -Wno-strict-prototypes

# With NDEBUG (CONFIG_NDEBUG) assert() is empty: a variable that only an
# assert() reads is then set but not used (btc_hh.c).

BLUEDROID_CFLAGS += -Wno-unused-but-set-variable

# Clang warns of more in this code than GCC: fields of variable size
# (BT_HDR) before the end of a structure (a GNU extension), conversions
# between the stack's parallel enumerations, constant masks in conditions
# and unused static inline functions.

ifeq ($(CONFIG_ARCH_TOOLCHAIN_CLANG),y)
BLUEDROID_CFLAGS += -Wno-gnu-variable-sized-type-not-at-end
BLUEDROID_CFLAGS += -Wno-enum-conversion -Wno-constant-logical-operand
BLUEDROID_CFLAGS += -Wno-unused-function
endif

# The stack defines UNUSED() as below; so does NuttX's compiler.h unless it
# is already defined.  The same definition on both sides keeps either from
# redefining the other's.

BLUEDROID_CFLAGS += "-DUNUSED(x)=(void)(x)"

# On a 64-bit target the stack still casts pointers to 32-bit integers, to
# print them in traces only; those that kept pointers in integers are
# patched (patches/0001-*).

BLUEDROID_CFLAGS += -Wno-pointer-to-int-cast

# l2c_ble.c declares ESP-IDF's esp_system_get_time() (microseconds since
# boot) itself: the port's equivalent takes its place.

BLUEDROID_CFLAGS += -Desp_system_get_time=bluedroid_timer_get_time

# The osi layer's generic names (list_new() ...) get a prefix.

BLUEDROID_CFLAGS += -include $(BLUEDROID_ROOT)$(DELIM)port$(DELIM)include$(DELIM)bluedroid_osi.h

$(foreach f,$(BLUEDROID_SRCS),$(eval $(f)_CFLAGS += $(BLUEDROID_CFLAGS)))
$(foreach f,$(BLUEDROID_SRCS),$(eval $(f)_CELFFLAGS += $(BLUEDROID_CFLAGS)))

# The SBC codec's fixed-point arithmetic lets signed sums wrap around.

$(foreach f,$(BLUEDROID_SBC),$(eval $(f)_CFLAGS += -fwrapv))
$(foreach f,$(BLUEDROID_SBC),$(eval $(f)_CELFFLAGS += -fwrapv))

ifneq ($(CONFIG_BLUEDROID_DEMO),)
PROGNAME  = bluedroid
PRIORITY  = $(CONFIG_BLUEDROID_DEMO_PRIORITY)
STACKSIZE = $(CONFIG_BLUEDROID_DEMO_STACKSIZE)
MODULE    = $(CONFIG_BLUEDROID_DEMO)
MAINSRC   = bluedroid_main.c
endif

# Download, unless a tree is already there (a clone of ESP-IDF made by
# hand, for instance).  The tree appears under its name only once it is
# complete and patched.

$(BLUEDROID_UNPACK):
	$(Q) echo "Downloading: ESP-IDF $(BLUEDROID_VERSION) (components/bt)"
	$(call DELDIR, $@.tmp)
	$(Q) git init -q $@.tmp
	$(Q) git -C $@.tmp sparse-checkout set --cone \
	       components/bt/host/bluedroid components/bt/common \
	       components/bt/ble_profiles/common
	$(Q) git -C $@.tmp fetch -q --depth 1 --filter=blob:none \
	       $(BLUEDROID_URL) $(BLUEDROID_VERSION)
	$(Q) git -C $@.tmp checkout -q FETCH_HEAD
	$(Q) for p in $(BLUEDROID_PATCHES); do \
	       patch -s -N -p1 -d $@.tmp < $$p || exit 1; \
	     done
	$(Q) mv $@.tmp $@

context:: $(BLUEDROID_UNPACK)

distclean::
	$(call DELDIR, $(BLUEDROID_UNPACK))
	$(call DELDIR, $(BLUEDROID_UNPACK).tmp)

include $(APPDIR)/Application.mk
