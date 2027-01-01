#!/usr/bin/env bash
############################################################################
# apps/graphics/lvgl/gen_kconfig.sh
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

# Regenerate Kconfig from the Kconfig of an LVGL release.
#
# The upstream file is downloaded (or read from a local copy), its entries
# named in Kconfig.nuttx are replaced and it is wrapped in the GRAPHICS_LVGL
# menu.  Run it when
# bumping LVGL, then update the archive hash in Makefile and CMakeLists.txt.

set -e

usage()
{
  echo "USAGE: $0 <version> [<upstream Kconfig>]"
  echo ""
  echo "  <version>            LVGL release, e.g. 9.6.1"
  echo "  <upstream Kconfig>   Use this file instead of downloading it"
  echo ""
  echo "  LVGL_KCONFIG_URL overrides the download location."
  exit 1
}

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
  usage
fi

VERSION=$1
case "$VERSION" in
  [0-9]*.[0-9]*.[0-9]*) ;;
  *) usage ;;
esac

WD=$(cd "$(dirname "$0")" && pwd)
TMPDIR=$(mktemp -d)
trap 'rm -rf "$TMPDIR"' EXIT

if [ $# -eq 2 ]; then
  cp "$2" "$TMPDIR/Kconfig"
else
  URL=${LVGL_KCONFIG_URL:-https://raw.githubusercontent.com/lvgl/lvgl/v$VERSION/Kconfig}
  echo "Downloading: $URL"
  curl -fsSL -o "$TMPDIR/Kconfig" "$URL"
fi

# The upstream file must belong to the requested release

KVERSION=$(awk '
  /^[ \t]*config LVGL_VERSION_(MAJOR|MINOR|PATCH)/ { want = 1; next }
  want && /^[ \t]*default/ { v = v (v == "" ? "" : ".") $2; want = 0 }
  END { print v }' "$TMPDIR/Kconfig")

if [ "$KVERSION" != "$VERSION" ]; then
  echo "ERROR: upstream Kconfig is for LVGL $KVERSION, not $VERSION"
  exit 1
fi

# Replace the upstream entries named in Kconfig.nuttx.  An entry ends at the
# first non-blank line indented no deeper than its "config" line, so the
# layout of the upstream file does not matter.

awk '
  function width(line,    i, c, w) {
    w = 0
    for (i = 1; i <= length(line); i++) {
      c = substr(line, i, 1)
      if (c == "\t") w = w - w % 8 + 8
      else if (c == " ") w++
      else break
    }
    return w
  }

  function name(line) {
    if (match(line, /^[ \t]*(menu)?config[ \t]+[A-Za-z0-9_]+[ \t]*$/)) {
      sub(/^[ \t]*(menu)?config[ \t]+/, "", line)
      sub(/[ \t]*$/, "", line)
      return line
    }
    return ""
  }

  FNR == 1 { file++ }

  # Pass 1: the symbols upstream defines

  file == 1 { if ((n = name($0)) != "") upstream[n] = 1; next }

  # Pass 2: group the NuttX entries under the upstream entry they replace

  file == 2 {
    if ((n = name($0)) != "") {
      if (n in upstream) { group = n; order[++ngroups] = n; text[n] = "" }
      else if (group == "") {
        printf "ERROR: Kconfig.nuttx: %s is not defined upstream\n", n > "/dev/stderr"
        failed = 1; exit 1
      }
    }
    if (group != "" && $0 !~ /^#/) text[group] = text[group] $0 "\n"
    next
  }

  # Pass 3: copy upstream, swapping the grouped entries

  skipping && ($0 ~ /^[ \t]*$/ || width($0) > depth) { next }
  skipping { skipping = 0; print "" }

  {
    n = name($0)
    if (n != "" && (n in text) && !(n in done)) {
      done[n] = 1
      skipping = 1
      depth = width($0)
      indent = substr($0, 1, match($0, /[^ \t]/) - 1)
      body = text[n]
      sub(/\n+$/, "", body)
      nlines = split(body, lines, "\n")
      for (i = 1; i <= nlines; i++)
        print (lines[i] == "" ? "" : indent lines[i])
      next
    }
    print
  }

  END {
    if (failed) exit 1
    if (skipping) print ""
    for (i = 1; i <= ngroups; i++)
      if (!(order[i] in done)) {
        printf "ERROR: %s was not replaced\n", order[i] > "/dev/stderr"
        exit 1
      }
  }' "$TMPDIR/Kconfig" "$WD/Kconfig.nuttx" "$TMPDIR/Kconfig" \
  > "$TMPDIR/Kconfig.nuttx"

{
  cat <<EOF
############################################################################
# apps/graphics/lvgl/Kconfig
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
#
# For a description of the syntax of this configuration file,
# see the file kconfig-language.txt in the NuttX tools repository.
#
# Generated by gen_kconfig.sh from the Kconfig of LVGL v$VERSION and
# Kconfig.nuttx.  Do not edit: change Kconfig.nuttx and regenerate.
#

menuconfig GRAPHICS_LVGL
	bool "Light and Versatile Graphic Library (LVGL)"
	default n
	---help---
		Enable support for the LVGL GUI library.

if GRAPHICS_LVGL

EOF

  sed -e '1{/^# Generated file/d}' "$TMPDIR/Kconfig.nuttx" | sed -e '1{/^$/d}'

  cat <<EOF

config LV_OPTLEVEL
	string "Customize compilation optimization level"
	default ""

endif # GRAPHICS_LVGL
EOF
} > "$WD/Kconfig"

echo "Generated: $WD/Kconfig (LVGL v$VERSION)"
