############################################################################
# apps/testing/net/webclient/host/Makefile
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

# Tests of netutils/webclient_ng on the host, see README.md.  NuttX does not
# use this file.

CC      ?= cc
FUZZCC  ?= clang
PYTHON  ?= python3
BUILD   ?= build
SECONDS ?= 60
SAN     ?= -fsanitize=address,undefined -fno-sanitize-recover=undefined

CMOCKA_VERSION = 1.1.5
CMOCKA_URL = https://cmocka.org/files/1.1/cmocka-$(CMOCKA_VERSION).tar.xz
CMOCKA_SHA256 = f0ccd8242d55e2fd74b16ba518359151f6f8383ff8aef4976e48393f77bba8b6
CMOCKA ?= $(BUILD)/cmocka-$(CMOCKA_VERSION)

APPS  = ../../../..
LIB   ?= $(APPS)/netutils/webclient_ng
HDRS  = Makefile fake.h ../webclient_test.h $(wildcard include/nuttx/*.h)
HDRS += $(wildcard $(LIB)/*.h) $(APPS)/include/netutils/webclient.h

override CPPFLAGS += -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Iinclude
override CPPFLAGS += -I$(APPS)/include -I$(LIB) -I..
override CPPFLAGS += -D_GNU_SOURCE -D_DARWIN_C_SOURCE
WARN = -Wall -Wextra -Werror -Wno-unused-parameter -Wno-sign-compare
WARN += -Wno-missing-field-initializers

LIBSRCS  = $(LIB)/webclient.c $(LIB)/webclient_conn.c
LIBSRCS += $(LIB)/webclient_parser.c $(LIB)/webclient_request.c
LIBSRCS += $(LIB)/webclient_url.c

# With the fake network the library uses functions of fake.c in place of
# these ones of the C library

FAKES  = malloc calloc free snprintf socket connect send recv setsockopt
FAKES += getsockopt getaddrinfo freeaddrinfo fcntl poll clock_gettime
FAKE   = $(foreach f,$(FAKES),-D$(f)=fake_$(f)) -Dclose=fake_closefd
LOCAL  = -DCONFIG_WEBCLIENT_NET_LOCAL=1

.PHONY: all check test faults memory replay int16 limits fuzz coverage
.PHONY: mutants proof https cmocka clean

.SECONDARY:

all: check

check: test faults memory replay int16 limits

$(BUILD):
	mkdir -p $@

# The complete test program of NuttX, in some configurations

CONFIGS = default line64 line2560 nolimits noassert noproxy noredirect small \
          fast notls nononblocking noupload onlytls minimal

FLAGS_line64   = -DCONFIG_WEBCLIENT_MAXHTTPLINE=64
FLAGS_line2560 = -DCONFIG_WEBCLIENT_MAXHTTPLINE=2560
FLAGS_nolimits = -DCONFIG_WEBCLIENT_MAXHEADERS=0
FLAGS_noassert = -DHOST_NO_ASSERTIONS -DCONFIG_WEBCLIENT_NET_LOCAL=1
FLAGS_noassert += -DCONFIG_WEBCLIENT_MAXREDIRECT=3
FLAGS_noproxy  = -DHOST_NO_PROXY
FLAGS_noredirect = -DCONFIG_WEBCLIENT_MAXREDIRECT=0
FLAGS_fast     = -DHOST_NOT_FULL
FLAGS_small    = $(FLAGS_noproxy) $(FLAGS_noredirect)
FLAGS_notls    = -DHOST_NO_TLS
FLAGS_nononblocking = -DHOST_NO_NONBLOCKING
FLAGS_noupload = -DHOST_NO_UPLOAD
FLAGS_onlytls  = $(FLAGS_small) $(FLAGS_nononblocking) $(FLAGS_noupload)
FLAGS_minimal  = $(FLAGS_onlytls) $(FLAGS_notls)

TESTSRCS  = $(LIBSRCS) $(LIB)/webclient_compat.c
TESTSRCS += $(APPS)/netutils/codecs/urldecode.c host.c
TESTSRCS += $(wildcard ../webclient_*.c)
TESTFLAGS = $(CPPFLAGS) $(WARN) -DHOST_LOG -Dgetaddrinfo=host_getaddrinfo
TESTFLAGS += -I$(CMOCKA)/include -g -O1 -pthread

$(BUILD)/cmocka.o: $(CMOCKA)/src/cmocka.c | $(BUILD)
	$(CC) -I$(CMOCKA)/include -D_GNU_SOURCE -D_DARWIN_C_SOURCE \
	  -DHAVE_SIGNAL_H=1 -DHAVE_CLOCK_REALTIME=1 -DHAVE_STRUCT_TIMESPEC=1 \
	  -w -g -O1 -c $< -o $@

$(CMOCKA)/src/cmocka.c:
	@echo "cmocka is missing: \"make cmocka\" gets it, or set CMOCKA to its"
	@echo "directory"; exit 1

$(BUILD)/test-%: $(TESTSRCS) $(HDRS) $(BUILD)/cmocka.o | $(BUILD)
	$(CC) $(TESTFLAGS) $(SAN) $(FLAGS_$*) $(TESTSRCS) $(BUILD)/cmocka.o -o $@

run-%: $(BUILD)/test-%
	@$< > $<.log 2>&1 || { cat $<.log; echo "FAIL $*"; exit 1; }
	@echo "PASS $*: $$(grep -c '       OK ' $<.log) tests, skipped:" \
	  $$(grep '^\[  SKIPPED \] test_' $<.log | sort -u | wc -l)

test: $(CONFIGS:%=run-%)

cmocka: | $(BUILD)
	curl -fL $(CMOCKA_URL) -o $(BUILD)/cmocka.tar.xz
	echo "$(CMOCKA_SHA256)  $(BUILD)/cmocka.tar.xz" | shasum -a 256 -c
	tar -xf $(BUILD)/cmocka.tar.xz -C $(BUILD)

# With the fake network: each call fails once

$(BUILD)/fake-%.o: $(LIB)/%.c $(HDRS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(WARN) $(SAN) -g -O1 $(FAKE) $(LOCAL) -c $< -o $@

FAKEOBJS = $(LIBSRCS:$(LIB)/%.c=$(BUILD)/fake-%.o)

$(BUILD)/faults: faults.c fake.c $(FAKEOBJS) $(HDRS)
	$(CC) $(CPPFLAGS) $(WARN) $(SAN) $(LOCAL) -g -O1 faults.c fake.c \
	  $(FAKEOBJS) -o $@

faults: $(BUILD)/faults
	$<

# With the fake network: heap and stack.  A sanitizer would need both.

$(BUILD)/memory-%.o: $(LIB)/%.c $(HDRS) | $(BUILD)
	$(CC) $(CPPFLAGS) -DHOST_NO_ASSERTIONS $(WARN) -Os $(FAKE) -c $< -o $@

MEMOBJS = $(LIBSRCS:$(LIB)/%.c=$(BUILD)/memory-%.o)

$(BUILD)/memory: memory.c fake.c $(MEMOBJS) $(HDRS)
	$(CC) $(CPPFLAGS) $(WARN) -Os memory.c fake.c $(MEMOBJS) -pthread -o $@

memory: $(BUILD)/memory
	$<

# An int with 16 bits, and options that are too small: these are an error

$(BUILD)/int16: int16.c $(LIB)/webclient_url.c $(HDRS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(WARN) $(SAN) -g -O1 int16.c -o $@

int16: $(BUILD)/int16
	$<

LIMITS = MAXHTTPLINE=27 MAXHOSTNAME=15 MAXFILENAME=1

limit-%: | $(BUILD)
	@$(CC) $(CPPFLAGS) -DCONFIG_WEBCLIENT_$* -c $(LIB)/webclient_url.c \
	  -o $(BUILD)/$@.o > $(BUILD)/$@.log 2>&1; \
	  grep -q "is too small" $(BUILD)/$@.log && echo "PASS $@"

limits: $(LIMITS:%=limit-%)

# The fuzz targets.  The first inputs come from the tables of the tests.
# "replay" runs these once, and needs no libFuzzer.

TARGETS = parser url client proxy

FUZZSRC_parser = fuzz_parser.c
FUZZSRC_url    = fuzz_url.c
FUZZSRC_client = fuzz_client.c
FUZZSRC_proxy  = fuzz_client.c -DFUZZ_PROXY

$(BUILD)/seeds: seeds.c ../webclient_answers.c ../webclient_framing.c $(HDRS)
	mkdir -p $(TARGETS:%=$(BUILD)/seeds.d/%)
	$(CC) $(CPPFLAGS) $(WARN) seeds.c ../webclient_answers.c \
	  ../webclient_framing.c -o $@
	$@ $(BUILD)/seeds.d

$(BUILD)/replay-%: fuzz_parser.c fuzz_url.c fuzz_client.c replay.c fake.c \
  $(FAKEOBJS) $(HDRS)
	$(CC) $(CPPFLAGS) $(WARN) $(SAN) $(LOCAL) -g -O1 $(FUZZSRC_$*) replay.c \
	  fake.c \
	  $(FAKEOBJS) -o $@

replay-%: $(BUILD)/replay-% $(BUILD)/seeds
	@$< $(BUILD)/seeds.d/$*/*

replay: $(TARGETS:%=replay-%)

FUZZSAN = -fsanitize=address,undefined,fuzzer-no-link
FUZZSAN += -fno-sanitize-recover=undefined

$(BUILD)/fuzzlib-%.o: $(LIB)/%.c $(HDRS) | $(BUILD)
	$(FUZZCC) $(CPPFLAGS) $(WARN) $(FUZZSAN) -g -O1 $(FAKE) $(LOCAL) \
	  -c $< -o $@

FUZZOBJS = $(LIBSRCS:$(LIB)/%.c=$(BUILD)/fuzzlib-%.o)

$(BUILD)/fuzz-%: fuzz_parser.c fuzz_url.c fuzz_client.c fake.c $(FUZZOBJS) \
  $(HDRS)
	$(FUZZCC) $(CPPFLAGS) $(WARN) $(FUZZSAN) $(LOCAL) -fsanitize=fuzzer \
	  -g -O1 \
	  $(FUZZSRC_$*) fake.c $(FUZZOBJS) -o $@

fuzz-%: $(BUILD)/fuzz-% $(BUILD)/seeds
	@mkdir -p $(BUILD)/corpus/$*
	@echo "$* for $(SECONDS) s, log in $<.log"
	@$< -max_total_time=$(SECONDS) -timeout=10 -max_len=2000 \
	  -dict=webclient.dict -print_final_stats=1 \
	  -artifact_prefix=$(BUILD)/crash-$*- $(BUILD)/corpus/$* \
	  $(BUILD)/seeds.d/$* > $<.log 2>&1 || { cat $<.log; exit 1; }
	@echo "$*: $$(grep number_of_executed $<.log)"

fuzz: $(TARGETS:%=fuzz-%)

# Which lines and branches do these tests reach?

ifeq ($(shell uname),Darwin)
  LLVM ?= xcrun
endif

COVFLAGS = -fprofile-instr-generate -fcoverage-mapping -O0 -g
COVBINS  = test-default test-noassert faults replay-parser replay-url
COVBINS += replay-client replay-proxy

coverage:
	$(MAKE) BUILD=$(BUILD)/coverage SAN="$(COVFLAGS)" CC="$(FUZZCC)" \
	  CMOCKA=$(abspath $(CMOCKA)) $(COVBINS:%=$(BUILD)/coverage/%) \
	  $(BUILD)/coverage/seeds
	./coverage.sh $(BUILD)/coverage $(LIB) $(COVBINS)

# One error at a time in a copy of the library: "check" has to find each

mutants: $(BUILD)/cmocka.o $(BUILD)/seeds
	$(PYTHON) mutants.py --build $(BUILD)/mutants --cmocka $(CMOCKA) \
	  --cc "$(CC)" $(MUTANTS)

# The proofs for the parser, with CBMC

proof:
	../cbmc/run.sh

# Real TLS, with OpenSSL, against servers of https.py on this computer

SSLFLAGS ?= $(shell pkg-config --cflags --libs openssl)

$(BUILD)/https: https.c $(LIBSRCS) $(HDRS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(WARN) $(SAN) -g -O1 https.c $(LIBSRCS) $(SSLFLAGS) \
	  -o $@

https: $(BUILD)/https
	$(PYTHON) https.py $< $(BUILD)/https.d

clean:
	rm -rf $(BUILD)
