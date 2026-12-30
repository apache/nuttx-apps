#!/usr/bin/env python3
############################################################################
# apps/testing/net/webclient/host/mutants.py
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
"""Do the tests find an error in the library?

This makes one small change at a time in a copy of the library, and runs the
injected failures, the first inputs of the fuzz targets, the check of the
memory and the test program.  One of them has to fail.  A change that nothing
finds is either listed in mutants.txt, with the reason, or a test is missing.
"""

import argparse
import concurrent.futures
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
APPS = os.path.normpath(os.path.join(HERE, "../../../.."))
LIB = os.path.join(APPS, "netutils/webclient_ng")

FILES = [
    "webclient.c",
    "webclient_conn.c",
    "webclient_parser.c",
    "webclient_request.c",
    "webclient_url.c",
    "webclient_compat.c",
]

# What to replace by what, in code without comments and strings

SWAPS = [
    (r"==", "!="),
    (r"!=", "=="),
    (r"<=", "<"),
    (r">=", ">"),
    (r"(?<![<\-])<(?![<=])", "<="),
    (r"(?<![\->])>(?![>=])", ">="),
    (r"&&", "||"),
    (r"\|\|", "&&"),
    (r"(?<=[\w)\]] )\+(?= )", "-"),
    (r"(?<=[\w)\]] )-(?= )", "+"),
    (r"(?<=[\w)\]])\+\+", "--"),
    (r"(?<=[\w)\]])--", "++"),
    (r"\btrue\b", "false"),
    (r"\bfalse\b", "true"),
    (r"\+=", "-="),
    (r"-=", "+="),
    (r"\bif \((?=[\w>\-.]+\))", "if (!"),
]

FAKES = (
    "malloc calloc free snprintf socket connect send recv setsockopt "
    "getsockopt getaddrinfo freeaddrinfo fcntl poll clock_gettime"
).split()


def code_of(text):
    """The text with blanks in place of comments, strings, the lines of the
    preprocessor and the messages for debugging."""

    def blank(match):
        return re.sub(r"[^\n]", " ", match.group(0))

    text = re.sub(  # Code that the tests are not built with
        r"(?<=#else)\n(?:  /\* No host name support|/\*+\n \* Name: wget_location|"
        r"  if \(ws->server->https\))"
        r".*?^#endif",
        blank,
        text,
        flags=re.M | re.S,
    )
    text = re.sub(r"/\*.*?\*/", blank, text, flags=re.S)
    text = re.sub(r'"(?:\\.|[^"\\])*"', blank, text)
    text = re.sub(r"'(?:\\.|[^'\\])*'", blank, text)
    text = re.sub(  # Code that the tests are not built with
        r"^#ifndef CONFIG_WEBCLIENT_(?:PROXY|NONBLOCKING|UPLOAD)\n.*?^#endif",
        blank,
        text,
        flags=re.M | re.S,
    )
    text = re.sub(r"^ *#(?:.*\\\n)*.*$", blank, text, flags=re.M)
    text = re.sub(
        r"\b(?:nerr|nwarn|ninfo|UNUSED|DEBUGASSERT|_CHECK_STATE|_SET_STATE)"
        r"\([^;]*;",
        blank,
        text,
    )
    return text


def find_mutants(name):
    """All changes of one file: (line, function, before, after, new text)"""

    with open(os.path.join(LIB, name)) as file:
        text = file.read()

    code = code_of(text)
    begin = code.find("\n{\n")
    changes = []

    for pattern, new in SWAPS:
        for match in re.finditer(pattern, code):
            changes.append((match.start(), match.end(), new))

    # Numbers, but not the size of an array or an index, and not "< 0",
    # because "<= 0" is the same change

    number = r"(?<![\w.\[])(?<!< )(?<!>= )(\d+)(?![\w.\]])"
    for match in re.finditer(number, code):
        changes.append((match.start(), match.end(), str(int(match[1]) + 1)))

    # Statements on one line that are no declaration

    for match in re.finditer(
        r"^ +(?:[\w>\-.\[\]*]+ *[+\-|&]?= [^;{}=]+|[\w>\-.]+(?:\+\+|--)"
        r"|\w+\([^;{}]*\)|break|continue);$",
        code,
        flags=re.M,
    ):
        indent = len(match[0]) - len(match[0].lstrip())
        changes.append((match.start() + indent, match.end(), ";"))

    for start, end, new in sorted(set(changes)):
        if start < begin or text[start:end] == new:
            continue
        body = code.rfind("\n{\n", 0, start)
        head = code[code.rfind("\n\n", 0, body) : body]
        function = re.search(r"(\w+)\(", head)[1]
        first = text.rfind("\n", 0, start) + 1
        last = text.find("\n", end)
        changed = text[:start] + new + text[end:]
        yield (
            text.count("\n", 0, start) + 1,
            function,
            text[first:last].strip(),
            (text[first:start] + new + text[end:last]).strip(),
            changed,
        )


class Builder:
    """Build and run the tests for one changed file"""

    def __init__(self, args):
        self.args = args
        self.build = os.path.abspath(args.build)
        os.makedirs(self.build, exist_ok=True)
        common = [
            "-w",
            "-g",
            "-ftrivial-auto-var-init=pattern",
            "-U_FORTIFY_SOURCE",
            "-D_FORTIFY_SOURCE=0",
            "-D_GNU_SOURCE",
            "-D_DARWIN_C_SOURCE",
            "-I" + os.path.join(HERE, "include"),
            "-I" + os.path.join(APPS, "include"),
            "-I" + LIB,
            "-I" + os.path.dirname(HERE),
            "-I" + os.path.join(args.cmocka, "include"),
        ]
        small = common + ["-Os"]
        common = common + [
            "-O1",
            "-DCONFIG_WEBCLIENT_NET_LOCAL=1",
            "-fsanitize=address,undefined",
            "-fno-sanitize-recover=undefined",
        ]
        fakes = ["-D%s=fake_%s" % (f, f) for f in FAKES]
        fakes.append("-Dclose=fake_closefd")
        test = ["-DHOST_LOG", "-Dgetaddrinfo=host_getaddrinfo", "-pthread"]

        # "small" is for memory.c: there are no sanitizers and assertions

        self.flags = {
            "test": common + test + ["-DHOST_NO_ASSERTIONS"],
            "fake": common + fakes,
            "fakesmall": small + fakes + ["-DHOST_NO_ASSERTIONS"],
            "plain": common,
            "small": small,
        }

        # The parts that do not change

        parent = os.path.dirname(HERE)
        cmocka = os.path.join(args.cmocka, "src/cmocka.c")
        self.objects = {"test": {}, "fake": {}, "fakesmall": {}}
        jobs = []
        for name in FILES:
            for kind in self.objects:
                path = self.path("%s-%s.o" % (kind, name))
                self.objects[kind][name] = path
                jobs.append((kind, os.path.join(LIB, name), path, []))

        self.tests = []
        sources = [os.path.join(HERE, "host.c")]
        sources += [os.path.join(APPS, "netutils/codecs/urldecode.c")]
        sources += [
            os.path.join(parent, f)
            for f in sorted(os.listdir(parent))
            if f.endswith(".c")
        ]
        for source in sources:
            path = self.path("t-" + os.path.basename(source) + ".o")
            self.tests.append(path)
            jobs.append(("test", source, path, []))

        path = self.path("t-cmocka.o")
        self.tests.append(path)
        jobs.append(("plain", cmocka, path, ["-DHAVE_SIGNAL_H=1"]))

        self.fakes = {}
        for name, source, extra in (
            ("faults", "faults.c", []),
            ("parser", "fuzz_parser.c", []),
            ("url", "fuzz_url.c", []),
            ("client", "fuzz_client.c", []),
            ("proxy", "fuzz_client.c", ["-DFUZZ_PROXY"]),
            ("replay", "replay.c", []),
            ("fake", "fake.c", []),
            ("memory", "memory.c", []),
            ("fakesmall", "fake.c", []),
        ):
            path = self.path("f-%s.o" % name)
            self.fakes[name] = path
            kind = "small" if name in ("memory", "fakesmall") else "plain"
            jobs.append((kind, os.path.join(HERE, source), path, extra))

        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            if not all(pool.map(lambda job: self.compile(*job), jobs)):
                sys.exit("The library or the tests do not build")

    def path(self, name):
        return os.path.join(self.build, name)

    def run(self, command, log=None, seconds=120):
        """The exit code, or -1 if there was no end in time"""

        try:
            return subprocess.run(
                command,
                stdout=log or subprocess.DEVNULL,
                stderr=subprocess.STDOUT,
                timeout=seconds,
            ).returncode
        except subprocess.TimeoutExpired:
            return -1

    def compile(self, kind, source, target, extra):
        command = [self.args.cc] + self.flags[kind] + extra
        return self.run(command + ["-c", source, "-o", target]) == 0

    def link(self, objects, target, kind="plain"):
        command = [self.args.cc] + self.flags[kind] + ["-pthread"]
        return self.run(command + objects + ["-o", target]) == 0

    def programs(self, objects, target):
        """Link one program after the other: (its name, the command)"""

        library = {k: list(v.values()) for k, v in objects.items()}
        for kind in ("fake", "fakesmall"):
            library[kind].remove(objects[kind]["webclient_compat.c"])

        for part in ("faults", "url", "parser", "client", "proxy"):
            command = [target]
            files = [self.fakes[part], self.fakes["fake"]]
            if part != "faults":
                seeds = os.path.join(self.args.seeds, part)
                files.append(self.fakes["replay"])
                for seed in sorted(os.listdir(seeds)):
                    command.append(os.path.join(seeds, seed))
            yield part, command, self.link(files + library["fake"], target)

        files = [self.fakes["memory"], self.fakes["fakesmall"]]
        files += library["fakesmall"]
        yield "memory", [target], self.link(files, target, "small")

        files = self.tests + library["test"]
        yield "test", [target], self.link(files, target)

    def found_by(self, name, text, number):
        """Which test finds this change?  None if there is none."""

        base = self.path("m%d" % number)
        source = "%s-%s" % (base, name)
        target = base + "-run"
        made = [source, target]
        with open(source, "w") as file:
            file.write(text)

        try:
            objects = {}
            for kind in self.objects:
                objects[kind] = dict(self.objects[kind])
                objects[kind][name] = "%s-%s.o" % (base, kind)
                made.append(objects[kind][name])
                if not self.compile(kind, source, objects[kind][name], []):
                    return "compiler"

            for part, command, linked in self.programs(objects, target):
                if not linked:
                    sys.exit("%s does not link" % part)
                if self.run(command, seconds=30) != 0:
                    return part
        finally:
            for path in made:
                if os.path.exists(path):
                    os.unlink(path)

        return None


def read_known():
    """How many of the changes (file, function, before, after) are no error,
    from mutants.txt"""

    known = {}
    with open(os.path.join(HERE, "mutants.txt")) as file:
        lines = [line.strip() for line in file if line[0] not in "#\n"]

    for i in range(0, len(lines), 3):
        name, function, before = lines[i].split(": ", 2)
        key = (name, function, before, lines[i + 1])
        known[key] = known.get(key, 0) + 1

    return known


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", default="build/mutants")
    parser.add_argument("--seeds", default="build/seeds.d")
    parser.add_argument("--cmocka", required=True)
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--list", action="store_true")
    parser.add_argument("files", nargs="*", default=FILES)
    args = parser.parse_args()

    known = read_known()
    mutants = []
    for name in args.files:
        mutants += [(name,) + m for m in find_mutants(name)]

    if args.list:
        for name, line, function, before, after, _ in mutants:
            print("%s:%d: %s: %s\n%s" % (name, line, function, before, after))
        return 0

    builder = Builder(args)
    count = {}
    missed = 0

    def check(item):
        number, (name, _, _, _, _, text) = item
        return builder.found_by(name, text, number)

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for found, mutant in zip(pool.map(check, enumerate(mutants)), mutants):
            name, line, function, before, after, _ = mutant
            key = (name, function, before, after)
            if found is None and known.get(key, 0) > 0:
                known[key] -= 1
                found = "no error, see mutants.txt"
            count[found] = count.get(found, 0) + 1
            if found is None:
                missed += 1
                print("%s:%d: %s: %s" % (name, line, function, before))
                print("%s\n" % after)
                sys.stdout.flush()

    for key, left in known.items():
        if left > 0 and key[0] in args.files:
            missed += 1
            print("%s: %s: %s\n%s" % key)
            print("This is in mutants.txt, but a test finds it\n")

    count["nothing"] = count.pop(None, 0)
    print("%d changes, found by:" % len(mutants))
    for name in sorted(count):
        print("%6d %s" % (count[name], name))

    return 1 if missed > 0 else 0


if __name__ == "__main__":
    sys.exit(main())
