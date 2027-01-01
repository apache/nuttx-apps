# CPU core sources and changes

## Musashi

Source: https://github.com/kstenerud/Musashi at
`313ebf1bd9f4d0d93341eb5ce21fd8a119e9dbdd`.
The Make build applies `musashi-core.patch` to a private copy before
running the opcode generator. Do not edit the generated handlers.
The bundled SoftFloat Release 2b sources carry separate terms in
`musashi/softfloat/softfloat.c`; the Musashi notice does not cover them.
The emulated 68000 has no floating-point unit.

```text
MUSASHI
                               Version 4.60

A portable Motorola M680x0 processor emulation engine.
Copyright Karl Stenerud.  All rights reserved.
FPU and MMU by R. Belmont.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## Z80

Source: https://github.com/superzazu/z80 at `d64fe10a2274e5e40019b1086bf7d8990cbc5f23` (MIT).

Local changes: repeated DD/FD prefixes resume on the next step to bound stack use; unsupported opcodes do not log to the embedded console.

`BIT n,(HL)` no longer writes back to memory, which would shift the Genesis
bank latch at `0x6000`. IM 0 adds two T-states to the supplied opcode and
lets its fetch increment R once (`RST 38h` takes 13 T-states). `OTDR` takes
21 T-states on a repeat and 16 on the final iteration.

`tools/prepare_cores.sh` applies `z80-core.patch` after verification.

```text
MIT License

Copyright (c) 2019 Nicolas Allemand

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
