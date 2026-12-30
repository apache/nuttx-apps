# Tests of webclient_ng on a computer

These tests use the files of `netutils/webclient_ng` as they are, on Linux or
macOS, with gcc or clang. They need no NuttX configuration, and the build of
NuttX does not use this directory.

```
make cmocka        # once: get cmocka 1.1.5
make -j4 check
```

| Target | What it does |
|---|---|
| `check` | `test`, `faults`, `memory`, `int16`, `limits` and `replay` |
| `test` | All tests of `cmocka_webclient`, in several configurations (also without each of the parts that an option leaves out, and without all of them), with the address and undefined behavior sanitizers |
| `faults` | Each call that can fail does so once: `malloc()`, sockets, `poll()`, TLS. Also a request that is aborted at each place, a connection that is refused, and signals that interrupt an operation, with a clock that belongs to the test |
| `memory` | Fails if a request needs more heap, allocations or stack than the limits in `memory.c` |
| `int16` | The port of a URL if an `int` has only 16 bits |
| `limits` | Options that are too small stop the build |
| `replay` | The fuzz targets, only with their first inputs |
| `fuzz` | The fuzz targets with libFuzzer, for `SECONDS` (default 60) |
| `mutants` | Makes about 1000 small changes in a copy of the library, one at a time. The tests must find each one, or `mutants.txt` tells why it is no error. This takes some time |
| `coverage` | Lines and branches of the library that these tests reach |
| `https` | Real TLS with OpenSSL, against servers on this computer, also through a proxy |
| `proof` | The proofs for the parser with CBMC, see `../cbmc/run.sh` |

`fuzz` and `coverage` need clang with libFuzzer and the LLVM tools. On macOS
the one of Xcode is not enough:

```
make -j4 fuzz SECONDS=600 FUZZCC=/opt/homebrew/opt/llvm/bin/clang
make coverage FUZZCC=/opt/homebrew/opt/llvm/bin/clang LLVM=/opt/homebrew/opt/llvm/bin/
```

On a small device `cmocka_webclient` uses only some of the cuts and changes of
the answers, unless `CONFIG_TESTING_WEBCLIENT_FULL` is set. These tests always
use all of them; only the configuration `fast` has the small set.

`https` finds OpenSSL with pkg-config, or set `SSLFLAGS`. An input that a fuzz
target reports is in `build/crash-*`. `build/fuzz-NAME FILE` runs it again.

## How it works

`fake.c` has a network and a heap that are only functions. The Makefile gives
them to the library in place of the ones of the C library, so there is no
server and no real time, each run is the same, and each single call can fail.
The other tests use the scripts of `../webclient_script.c` or a small server
on 127.0.0.1.

The fuzz targets check more than that nothing crashes:

- `parser`: the pieces of an answer do not matter, the events come in their
  order, and the body is never longer than `Content-Length`.
- `url`: each URL, redirection and request of any size. A request can be
  parsed again, and no control character of a URL is in it.
- `client`: complete requests with any answers. The pieces do not matter,
  blocking and non-blocking give the same, all connections and all memory are
  given back, and another server does not get the `Authorization` and
  `Proxy-Authorization` headers.
- `proxy`: the same through a proxy. In a tunnel the result and the request
  must be the same as without a proxy, and each side only gets its headers.

The first inputs come from the tables of the tests (`seeds.c`).

## Results

From December 2026, for the first version of the library. Run the targets
again after a change.

| Check | Result |
|---|---|
| `test` | All pass, with gcc and clang, on Linux and macOS |
| `faults` | 11556 failures of single calls and 1831 aborted requests, all with the right result |
| `fuzz` | About 148 million inputs for the four targets together, nothing found |
| `mutants` | 1082 changes. 39 of them make no difference, all others are found or do not compile |
| `coverage` | 99.7 % of the lines, 97.1 % of the branches |
| `https` | 36 of 36 |

### Proofs

They are about `webclient_parser.c` only. With CBMC 6.11.0, all of them pass
for a line of 28 bytes: from any valid state of the parser, one more byte leads
to a valid state again or to an error, without an access outside of an object
and without the undefined behavior that CBMC checks. So this is true for an
answer of any length, if the data comes byte by byte.

The same is true for a line of 200 bytes, the default. There, two of the proofs
need about 21 GB of memory. Only the proofs for two bytes in one call, and for
the numbers, were not done with 200 bytes. `../cbmc/run.sh` has the details,
and what the proofs do not show. The other files of the library have
no proofs.

### Memory

With `-Os`, next to the numbers of `netutils/webclient`, the current client
in the tables. The flash is what stays in a program that calls `wget()`,
without the C library. The lines after the fourth one are what each part needs
of it, and an option can leave out:

| Flash in bytes | Cortex-M33 | ESP32-S3 |
|---|---|---|
| Current client | 4359 | 4957 |
| New client, everything | 5743 | 6553 |
| New client, without TLS | 5304 | 6113 |
| New client, without all five parts | 4198 | 4833 |
| The proxy | 320 | 336 |
| Redirections | 679 | 728 |
| TLS | 439 | 440 |
| Requests that do not block | 156 | 204 |
| Data to send | 287 | 264 |

| Bytes | Cortex-M33, current | new | ESP32-S3, current | new |
|---|---|---|---|---|
| Stack of `webclient_perform()` | 336 | 224 | 384 | 304 |
| Heap for a request | 624 | 380 | | |
| Heap for https through a proxy | 1360 | 448 | | |

The stack is without the C library, the TLS layer and the callbacks. In the
non-blocking mode, the path also needs `CONFIG_WEBCLIENT_MAXFILENAME` bytes of
heap. The application gives the buffer for the data, so it is not in these
numbers. `memory` fails if a change needs more than its limits.
