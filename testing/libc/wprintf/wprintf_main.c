/****************************************************************************
 * apps/testing/libc/wprintf/wprintf_main.c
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

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The size of the buffers in characters */

#define TEST_BUFSIZE 80

/* UTF-8 text and the same wide text: one, two, three and four bytes */

#define TEST_MBS     "a\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80"
#define TEST_WCS     L"a\x00e9\x20ac\x0001f600"

/* The output of swprintf() */

#define CHECK(want, fmt, ...) \
  check(want, fmt, swprintf(g_wbuf, TEST_BUFSIZE, fmt, ##__VA_ARGS__))

/* swprintf() must give the same characters as snprintf() */

#define SAME(fmt, ...) \
  same(fmt, swprintf(g_wbuf, TEST_BUFSIZE, L##fmt, ##__VA_ARGS__), \
       nofmt(g_buf, TEST_BUFSIZE, fmt, ##__VA_ARGS__))

/****************************************************************************
 * Private Data
 ****************************************************************************/

static wchar_t g_wbuf[TEST_BUFSIZE];
static char g_buf[TEST_BUFSIZE];
static int g_errors;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* All output goes through wprintf(): a stream has only one orientation */

static void result(FAR const char *name, bool ok)
{
  if (!ok)
    {
      g_errors++;
    }

  wprintf(L"%s: %s\n", ok ? "PASS" : "FAIL", name);
}

/* It has no format attribute: the compiler warns about some formats */

static int nofmt(FAR char *buf, size_t size, FAR const char *fmt, ...)
{
  va_list ap;
  int ret;

  va_start(ap, fmt);
  ret = vsnprintf(buf, size, fmt, ap);
  va_end(ap);
  return ret;
}

static bool check(FAR const wchar_t *want, FAR const wchar_t *fmt, int ret)
{
  if (ret == wcslen(want) && wcscmp(g_wbuf, want) == 0)
    {
      return true;
    }

  wprintf(L"\"%ls\" returned %d: \"%ls\", expected \"%ls\"\n", fmt, ret,
          g_wbuf, want);
  return false;
}

static bool same(FAR const char *fmt, int wret, int ret)
{
  int i;

  for (i = 0; i < TEST_BUFSIZE && g_wbuf[i] == (unsigned char)g_buf[i]; i++)
    {
      if (g_buf[i] == '\0' && wret == ret)
        {
          return true;
        }
    }

  wprintf(L"\"%s\" returned %d: \"%ls\", expected %d: \"%s\"\n", fmt, wret,
          g_wbuf, ret, g_buf);
  return false;
}

/* The numeric conversions.  With an option of printf() off, both functions
 * print the same question mark.
 */

static void test_number(void)
{
  bool ok = true;

  ok &= CHECK(L"n=42", L"n=%d", 42);
  ok &= CHECK(L"100%", L"%d%%", 100);

  ok &= SAME("%d|%i|%u", -42, 7, 3000000000u);
  ok &= SAME("%5d|%-5d|%05d|%+d|% d", 12, 12, 12, 12, 12);
  ok &= SAME("%o|%x|%X|%#x|%#o", 8, 255, 255, 255, 8);
  ok &= SAME("%hhd|%hd|%d", 300, 70000, 1);
  ok &= SAME("%ld|%lld|%llx|%d", -7l, -8ll, 0x123456789abull, 1);
  ok &= SAME("%jd|%zu|%td|%d", (intmax_t)-9, (size_t)10, (ptrdiff_t)-11, 1);
  ok &= SAME("%*d|%-*d|%*d|%d", 6, 1, 6, 2, -6, 3, 1);
  ok &= SAME("%.3d|%.*d|%8.3d|%.*d", 5, 4, 5, 5, -1, 5);
  ok &= SAME("%p|%d", (FAR void *)&ok, 1);
  result("integer conversions", ok);
}

static void test_float(void)
{
  bool ok = true;

  ok &= SAME("%f|%.2f|%e|%g|%d", 3.5, 2.125, 12345.678, 0.0001, 1);
  ok &= SAME("%10.3f|%-10.1f|%+.0e|%G|%d", -1.5, 1.5, 2.5, 1e-10, 1);
  ok &= SAME("%a|%A|%d", 1.5, -0.1, 1);
#ifdef CONFIG_HAVE_LONG_DOUBLE
  ok &= SAME("%Lf|%Lg|%d", 1.5l, 2.25l, 1);
#endif

#ifdef CONFIG_LIBC_FLOATINGPOINT
  ok &= CHECK(L"3.14", L"%.2f", 3.14159);
#endif

  result("floating point conversions", ok);
}

/* The width and the precision count wide characters, not bytes */

static void test_text(void)
{
  static const wchar_t noterm[2] =
  {
    L'x', 0x20ac
  };

  bool ok = true;

  ok &= CHECK(TEST_WCS, L"%s", TEST_MBS);
  ok &= CHECK(TEST_WCS, L"%ls", TEST_WCS);
  ok &= CHECK(TEST_WCS, TEST_WCS);
  ok &= CHECK(L"  " TEST_WCS L"|", L"%6s|", TEST_MBS);
  ok &= CHECK(L"  " TEST_WCS L"|", L"%*ls|", 6, TEST_WCS);
  ok &= CHECK(L"a\x00e9|", L"%.2s|", TEST_MBS);
  ok &= CHECK(L"  a\x00e9\x20ac|", L"%5.*ls|", 3, TEST_WCS);
  ok &= CHECK(L"x\x20ac", L"%.2ls", noterm);
  ok &= CHECK(L"A|\x20ac", L"%c|%lc", 'A', (wint_t)0x20ac);
  ok &= CHECK(L"  A|  \x20ac", L"%3c|%3lc", 'A', (wint_t)0x20ac);
  ok &= CHECK(L"|", L"%s|%ls", "", L"");
#ifdef CONFIG_LIBC_PRINTF_LEFT_JUSTIFY
  ok &= CHECK(TEST_WCS L"  |", L"%-6s|", TEST_MBS);
  ok &= CHECK(L"\x20ac  |", L"%*lc|", -3, (wint_t)0x20ac);
#endif

  result("text conversions", ok);

  /* The null character of %c is output, not the end */

  ok = swprintf(g_wbuf, TEST_BUFSIZE, L"a%cb%lcc", 0, (wint_t)0) == 5 &&
       wmemcmp(g_wbuf, L"a\0b\0c", 6) == 0;
  result("null character", ok);

  errno = 0;
  ok = swprintf(g_wbuf, TEST_BUFSIZE, L"%s", "a\xff") < 0 && errno == EILSEQ;
  result("invalid multibyte character", ok);
}

/* A buffer that is too small gives a negative value, unlike snprintf() */

static void test_size(void)
{
  bool ok;

  wmemset(g_wbuf, L'#', TEST_BUFSIZE);
  ok = swprintf(g_wbuf, 5, L"%d", 1234) == 4 &&
       wmemcmp(g_wbuf, L"1234\0#", 6) == 0;
  result("exact buffer", ok);

  wmemset(g_wbuf, L'#', TEST_BUFSIZE);
  ok = swprintf(g_wbuf, 4, L"%d", 1234) < 0 && g_wbuf[4] == L'#' &&
       swprintf(g_wbuf, 4, L"%ls", TEST_WCS) < 0 && g_wbuf[4] == L'#' &&
       swprintf(g_wbuf, 4, L"%50d", 1) < 0 && g_wbuf[4] == L'#' &&
       swprintf(g_wbuf, 1, L"x") < 0 && g_wbuf[1] != L'x' &&
       swprintf(g_wbuf, 1, L"") == 0 && g_wbuf[0] == L'\0';
  result("small buffer", ok);
}

static void test_count(void)
{
  int n = -1;
  bool ok;

  /* %n counts wide characters, and stores nothing with the option off */

  ok = CHECK(TEST_WCS L"|5", L"%s%n|%d", TEST_MBS, &n, 5);
#ifdef CONFIG_LIBC_PRINTF_PERCENT_N
  ok &= n == 4;
#else
  ok &= n == -1;
#endif

  result("count", ok);
}

static void test_numbered(void)
{
  bool ok = true;

  ok &= SAME("%2$d %1$d", 1, 2);
  ok &= SAME("%3$*1$d|%3$.*2$d", 5, 3, 42);
#ifdef CONFIG_LIBC_NUMBERED_ARGS
  ok &= CHECK(TEST_WCS L" 7 \x20ac", L"%3$s %1$d %2$lc", 7,
              (wint_t)0x20ac, TEST_MBS);
  ok &= CHECK(L"5000000000 -1 x", L"%1$lld %3$d %2$s", 5000000000ll, "x",
              -1);
#endif

  result("numbered arguments", ok);
}

/* As printf(): the rest of the format is text, and no argument is read */

static void test_unknown(void)
{
  bool ok = true;

  ok &= SAME("%d %y %d", 1, 2);
  ok &= SAME("abc%");
  ok &= SAME("abc%5l");
  result("unknown conversions", ok);
}

static ssize_t fail_write(FAR void *cookie, FAR const char *buf, size_t size)
{
  errno = ENOSPC;
  return -1;
}

static void test_stream(void)
{
  cookie_io_functions_t fail =
  {
    NULL, fail_write, NULL, NULL
  };

  FAR char *buf = NULL;
  FAR FILE *stream;
  size_t size;
  bool ok;

  /* The stream gets multibyte characters, and the count is wide */

  stream = open_memstream(&buf, &size);
  ok = stream != NULL;
  if (ok)
    {
      ok = fwprintf(stream, L"%ls=%d|%6s\n", TEST_WCS, 42, TEST_MBS) == 15;
      fclose(stream);
      ok &= strcmp(buf, TEST_MBS "=42|  " TEST_MBS "\n") == 0;
      free(buf);
    }

  result("fwprintf", ok);

  stream = fopencookie(NULL, "w", fail);
  ok = stream != NULL;
  if (ok)
    {
      setvbuf(stream, NULL, _IONBF, 0);
      ok = fwprintf(stream, L"x%d", 1) < 0 && ferror(stream);
      fclose(stream);
    }

  result("write error", ok);

  /* No character has the value of a surrogate */

  stream = fopen("/dev/null", "w");
  ok = stream != NULL;
  if (ok)
    {
      errno = 0;
      ok = fwprintf(stream, L"x%lc", (wint_t)0xd800) < 0 && errno == EILSEQ;
      fclose(stream);
    }

  result("invalid wide character", ok);
}

static int orient(int op)
{
  FAR FILE *stream = fopen("/dev/null", "w+");
  int ret = 0;

  if (stream == NULL)
    {
      return 0;
    }

  switch (op)
    {
      case 'W':
        fwide(stream, 1);
        fwide(stream, -1);
        break;

      case 'B':
        fwide(stream, -1);
        fwide(stream, 1);
        break;

      case 'c':
        fputwc(L'x', stream);
        break;

      case 's':
        fputws(L"x", stream);
        break;

      case 'p':
        fwprintf(stream, L"x");
        break;

      case 'g':
        fgetwc(stream);
        break;

      case 'u':
        ungetwc(L'x', stream);
        break;

      case 'C':
        fputc('x', stream);
        break;

      case 'P':
        fprintf(stream, "x");
        break;

      case 'G':
        fgetc(stream);
        break;

      case 'U':
        ungetc('x', stream);
        break;

      case 'E':
        fputwc(L'x', stream);
        clearerr(stream);
        break;

      case 'R':
        fputwc(L'x', stream);
        stream = freopen("/dev/null", "w", stream);
        break;
    }

  if (stream != NULL)
    {
      ret = fwide(stream, 0);
      ret = ret > 0 ? 1 : ret < 0 ? -1 : 0;
      fclose(stream);
    }

  return ret;
}

static void test_orientation(void)
{
  FAR const char *op;
  bool ok = true;

  result("new stream", orient(0) == 0);
  result("fwide", orient('W') == 1 && orient('B') == -1);

  for (op = "cspguE"; *op != '\0'; op++)
    {
      ok &= orient(*op) == 1;
    }

  result("wide input and output", ok);

  for (ok = true, op = "CPGU"; *op != '\0'; op++)
    {
      ok &= orient(*op) == -1;
    }

  result("byte input and output", ok);
  result("freopen", orient('R') == 0);
  result("stdout", fwide(stdout, 0) > 0);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  test_number();
  test_float();
  test_text();
  test_size();
  test_count();
  test_numbered();
  test_unknown();
  test_stream();
  test_orientation();

  wprintf(L"wprintf: %d errors\n", g_errors);
  return g_errors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
