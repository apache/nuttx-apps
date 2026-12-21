############################################################################
# apps/testing/drivers/crypto/Makefile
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

# Generic file system stress test application info
ifeq ($(CONFIG_TESTING_CRYPTO_3DES_CBC),y)
PROGNAME += des3cbc
MAINSRC  += 3descbc.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_AES_XTS),y)
PROGNAME += aesxts
MAINSRC  += aesxts.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_AES_CTR),y)
PROGNAME += aesctr
MAINSRC  += aesctr.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_AES_CBC),y)
PROGNAME += aescbc
MAINSRC  += aescbc.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_AES_GCM),y)
PROGNAME += aesgcm
MAINSRC  += aesgcm.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_HMAC),y)
PROGNAME += hmac
MAINSRC  += hmac.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_HASH),y)
PROGNAME += hash
MAINSRC +=  hash.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_CRC8),y)
PROGNAME += crc8
MAINSRC +=  crc8.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_CRC16),y)
PROGNAME += crc16
MAINSRC +=  crc16.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_CRC32),y)
PROGNAME += crc32
MAINSRC +=  crc32.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_AES_CMAC),y)
PROGNAME += aescmac
MAINSRC +=  aescmac.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_ECDSA),y)
PROGNAME += ecdsa
MAINSRC +=  ecdsa.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_ECDH),y)
PROGNAME += dhm ecdh
MAINSRC +=  dhm.c ecdh.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_RSA),y)
PROGNAME += rsa
MAINSRC +=  rsa.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_PBKDF2),y)
PROGNAME += pbkdf2
MAINSRC +=  pbkdf2.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_CHACHA20),y)
PROGNAME += chacha20
MAINSRC  += chacha20.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_CHACHA20_POLY1305),y)
PROGNAME += chachapoly
MAINSRC  += chachapoly.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_POLY1305),y)
PROGNAME += poly1305
MAINSRC  += poly1305.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_CAST_CBC),y)
PROGNAME += castcbc
MAINSRC  += castcbc.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_BLF_CBC),y)
PROGNAME += blfcbc
MAINSRC  += blfcbc.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_CLONE),y)
PROGNAME += clone
MAINSRC  += clone.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_ASYNC),y)
PROGNAME += async
MAINSRC  += async.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_KEY_MANAGEMENT),y)
PROGNAME += keymanagement
MAINSRC  += keymanagement.c
endif

ifeq ($(CONFIG_TESTING_CRYPTO_STATELESS),y)
PROGNAME += cmocka_stateless
MAINSRC  += stateless.c
endif

PRIORITY = $(CONFIG_TESTING_CRYPTO_PRIORITY)
STACKSIZE = $(CONFIG_TESTING_CRYPTO_STACKSIZE)
MODULE = $(CONFIG_TESTING_CRYPTO)

# Generic file system stress test

include $(APPDIR)/Application.mk
