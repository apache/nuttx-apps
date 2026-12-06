#!/usr/bin/env python3
# apps/testing/libc/rustabi/gen_table.py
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

# Generate rustabi_table.h from rust-lang/libc src/unix/nuttx/mod.rs.
#
# usage: gen_table.py <path/to/mod.rs> <libc-commit> [struct.field ...]
#            > rustabi_table.h
#
# A struct.field argument leaves that field's checks out.  A field that is
# gone from NuttX otherwise fails the build, which is the loudest report.
#
# The output holds three tables the rustabi test checks on the target:
#   - every integer constant, compared with the C macro of the same name
#   - each Rust struct, rebuilt as a C "mirror" struct from Rust's field
#     types, compared by size and by the offset and size of every public
#     field with the real NuttX struct
#   - opaque Rust types ([usize; N] blobs), which must be at least as big
#     as the NuttX type
#
# mod.rs is only parsed as text, never executed.

import ast
import re
import sys

# Rust types from libc's crate root and prelude, as C types
PRIM = {
    "u8": "uint8_t",
    "i8": "int8_t",
    "u16": "uint16_t",
    "i16": "int16_t",
    "u32": "uint32_t",
    "i32": "int32_t",
    "u64": "uint64_t",
    "i64": "int64_t",
    "usize": "uintptr_t",
    "isize": "intptr_t",
    "c_char": "char",
    "c_schar": "signed char",
    "c_uchar": "unsigned char",
    "c_short": "short",
    "c_ushort": "unsigned short",
    "c_int": "int",
    "c_uint": "unsigned int",
    "c_long": "long",
    "c_ulong": "unsigned long",
    "c_longlong": "long long",
    "c_ulonglong": "unsigned long long",
    "c_void": "void",
    "in_addr_t": "uint32_t",
    "in_port_t": "uint16_t",
}

# Structs that come from the crate root rather than nuttx/mod.rs
EXTRA_STRUCTS = """
    pub struct timespec {
        pub tv_sec: time_t,
        pub tv_nsec: c_long,
    }
    pub struct in6_addr {
        pub s6_addr: [u8; 16],
    }
    pub struct iovec {
        pub iov_base: *mut c_void,
        pub iov_len: size_t,
    }
"""

# Rust struct name -> C type, where it isn't "struct <name>"
C_TYPE = {
    "sem_t": "sem_t",
    "pthread_attr_t": "pthread_attr_t",
    "pthread_mutex_t": "pthread_mutex_t",
    "pthread_cond_t": "pthread_cond_t",
    "pthread_condattr_t": "pthread_condattr_t",
    "pthread_rwlock_t": "pthread_rwlock_t",
    "fd_set": "fd_set",
    "sigset_t": "sigset_t",
    "Dl_info": "Dl_info",
}

LICENSE = """\
/****************************************************************************
 * apps/testing/libc/rustabi/rustabi_table.h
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

"""

# Rust 4-byte-aligns in6_addr (#[repr(align(4))] in the crate root)
ALIGN = {"in6_addr": 4}


def strip_comments(src):
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    return re.sub(r"//[^\n]*", "", src)


def rust_int(expr):
    """Turn a Rust integer expression into Python syntax."""
    expr = re.sub(r"\bas\s+[\w:]+", "", expr)
    expr = re.sub(
        r"\b(0x[0-9a-fA-F_]+|0o[0-7_]+|0b[01_]+|[0-9][0-9_]*)_?"
        r"(?:[iu](?:8|16|32|64|128|size))?\b",
        lambda m: m.group(1).replace("_", ""),
        expr,
    )
    return expr.replace("!", "~")


def safe_eval(expr, names):
    """Evaluate +, -, *, <<, >>, |, &, ~ over ints and known names only."""
    ops = {
        ast.Add: lambda a, b: a + b,
        ast.Sub: lambda a, b: a - b,
        ast.Mult: lambda a, b: a * b,
        ast.LShift: lambda a, b: a << b,
        ast.RShift: lambda a, b: a >> b,
        ast.BitOr: lambda a, b: a | b,
        ast.BitAnd: lambda a, b: a & b,
    }

    def ev(node):
        if isinstance(node, ast.Expression):
            return ev(node.body)
        if isinstance(node, ast.Constant) and type(node.value) is int:
            return node.value
        if isinstance(node, ast.Name) and node.id in names:
            return names[node.id]
        if isinstance(node, ast.BinOp) and type(node.op) in ops:
            return ops[type(node.op)](ev(node.left), ev(node.right))
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub):
            return -ev(node.operand)
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Invert):
            return ~ev(node.operand)
        raise ValueError(ast.dump(node))

    return ev(ast.parse(expr, mode="eval"))


def parse_consts(src):
    consts = {}
    pat = r"^\s*(pub\s+)?const\s+([A-Za-z_][A-Za-z0-9_]*)\s*:\s*[\w:]+\s*=\s*([^;{]+);"
    for m in re.finditer(pat, src, re.M):
        try:
            consts[m.group(2)] = safe_eval(rust_int(m.group(3).strip()), consts)
        except (ValueError, SyntaxError):
            pass  # pointers, struct literals
    return consts


def parse_types(src):
    types = {}
    for m in re.finditer(r"^\s*pub\s+type\s+(\w+)\s*=\s*([^;]+);", src, re.M):
        types.setdefault(m.group(1), m.group(2).strip())  # first cfg arm wins
    return types


def parse_structs(src):
    structs = []
    for m in re.finditer(r"pub\s+struct\s+(\w+)\s*\{(.*?)\n\s*\}", src, re.S):
        fields = []
        for f in re.finditer(
            r"^\s*(pub\s+)?(?:r#)?(\w+)\s*:\s*([^,\n]+),", m.group(2), re.M
        ):
            fields.append((bool(f.group(1)), f.group(2), f.group(3).strip()))
        structs.append((m.group(1), fields))
    return structs


class Gen:
    def __init__(self, consts, types, struct_names):
        self.consts = consts
        self.types = types
        self.struct_names = struct_names

    def ctype(self, rty):
        """Return (C base type, array suffix) for a Rust type."""
        rty = rty.replace("crate::", "").strip()
        m = re.fullmatch(r"Padding<(.*)>", rty)
        if m:
            return self.ctype(m.group(1))
        m = re.fullmatch(r"\[(.*);\s*(.+)\]", rty)
        if m:
            base, suffix = self.ctype(m.group(1))
            n = safe_eval(rust_int(m.group(2)), self.consts)
            return base, "[%d]%s" % (n, suffix)
        if re.match(r"\*(mut|const)\s", rty):
            return "void *", ""
        if rty in PRIM:
            return PRIM[rty], ""
        if rty in ("size_t", "ssize_t"):
            return rty, ""
        if rty in self.struct_names:
            return "struct rust_%s" % rty.lower(), ""
        if rty in self.types:
            return self.ctype(self.types[rty])
        raise ValueError("unknown Rust type " + rty)


def main():
    modrs, rev = sys.argv[1], sys.argv[2]
    skip = set(sys.argv[3:])
    src = strip_comments(open(modrs).read())
    consts = parse_consts(src)
    types = parse_types(src)
    structs = parse_structs(EXTRA_STRUCTS) + parse_structs(src)
    gen = Gen(consts, types, {name for name, _ in structs})

    out = []
    w = out.append
    w(LICENSE.rstrip("\n"))
    w("")
    w("/* Generated by gen_table.py from rust-lang/libc %s" % rev)
    w(" * src/unix/nuttx/mod.rs.  Do not edit.")
    if skip:
        w(" *")
        w(" * Skipped fields:")
        for field in sorted(skip):
            w(" *   %s" % field)
    w(" *")
    w(" * Included several times by rustabi_main.c, each time with one of")
    w(" * RUSTABI_MIRRORS, RUSTABI_OPAQUE, RUSTABI_SIZE/RUSTABI_SIZE_MIN/")
    w(" * RUSTABI_FIELD or RUSTABI_CONST/RUSTABI_NOCONST defined.")
    w(" */")
    w("")
    w("/* Mirrors of the Rust structs, laid out from Rust's field types */")
    w("")
    w("#ifdef RUSTABI_MIRRORS")
    for name, fields in structs:
        attr = " aligned_data(%d)" % ALIGN[name] if name in ALIGN else ""
        w("struct%s rust_%s" % (attr, name.lower()))
        w("{")
        for _, fname, fty in fields:
            base, suffix = gen.ctype(fty)
            sep = "" if base.endswith("*") else " "
            # r_ prefix: NuttX defines some field names as macros
            w("  %s%sr_%s%s;" % (base, sep, fname, suffix))
        w("};")
        w("")
    w("#endif")
    w("")
    opaque = [n for n, f in structs if f and all(not p for p, _, _ in f)]
    w("/* Opaque in Rust: the NuttX type must fit */")
    w("")
    w("#ifdef RUSTABI_OPAQUE")
    for name in opaque:
        w(
            "RUSTABI_OPAQUE(%s, rust_%s)"
            % (C_TYPE.get(name, "struct " + name), name.lower())
        )
    w("#endif")
    w("")
    w("/* Laid out in Rust: every public field must match, and the size too")
    w(" * (or be at least the C size, when Rust has a private field)")
    w(" */")
    w("")
    w("#ifdef RUSTABI_SIZE")
    for name, fields in structs:
        if name in opaque:
            continue
        ctype = C_TYPE.get(name, "struct " + name)
        # A private field (a __reserved tail, storage) means Rust only
        # promises enough room, not the exact size
        padded = any(not public for public, _, _ in fields)
        w(
            "RUSTABI_%s(%s, rust_%s)"
            % ("SIZE_MIN" if padded else "SIZE", ctype, name.lower())
        )
        for public, fname, _ in fields:
            if "%s.%s" % (name, fname) in skip:
                continue  # listed at the top of the file
            if public:
                w("RUSTABI_FIELD(%s, rust_%s, %s)" % (ctype, name.lower(), fname))
    w("#endif")
    w("")
    w("/* Integer constants */")
    w("")
    w("#ifdef RUSTABI_CONST")
    for name, value in consts.items():
        if name.startswith("__") and name.endswith("__"):
            continue  # private size helpers, not C macros
        w("#ifdef %s" % name)
        w("RUSTABI_CONST(%s, %dll)" % (name, value))
        w("#else")
        w("RUSTABI_NOCONST(%s, %dll)" % (name, value))
        w("#endif")
    w("#endif")
    print("\n".join(out))


if __name__ == "__main__":
    main()
