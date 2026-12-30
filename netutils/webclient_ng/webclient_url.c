/****************************************************************************
 * apps/netutils/webclient_ng/webclient_url.c
 *
 * SPDX-License-Identifier: BSD-3-Clause
 * SPDX-FileCopyrightText: 2014, 2020 Gregory Nutt. All rights reserved.
 * SPDX-FileCopyrightText: 2011-2012 Gregory Nutt. All rights reserved.
 * SPDX-FileCopyrightText: 2007, 2009 Gregory Nutt. All rights reserved.
 * SPDX-FileCopyrightText: 2002 Adam Dunkels. All rights reserved.
 * SPDX-FileContributor: Gregory Nutt <gnutt@nuttx.org>
 * SPDX-FileContributor: Adam Dunkels <adam@dunkels.com>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above
 *    copyright notice, this list of conditions and the following
 *    disclaimer in the documentation and/or other materials provided
 *    with the distribution.
 * 3. The name of the author may not be used to endorse or promote
 *    products derived from this software without specific prior
 *    written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS
 * OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
 * GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 ****************************************************************************/

/* The parts of a URL (RFC 3986).  These functions use no memory but the one
 * of the caller, and know nothing about connections.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

#include "webclient_internal.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: has_control
 *
 * Description:
 *   Is there a character that cannot be in a URL and in a request?
 *
 ****************************************************************************/

static bool has_control(FAR const char *url)
{
  for (; *url != '\0'; url++)
    {
      if ((unsigned char)*url < ' ' || *url == 0x7f)
        {
          return true;
        }
    }

  return false;
}

/****************************************************************************
 * Name: parse_scheme
 *
 * Description:
 *   Go behind the scheme and the "//" after it.  The scheme has no case
 *   (RFC 3986 3.1).
 *
 ****************************************************************************/

static int parse_scheme(FAR const char **text, FAR bool *https)
{
  FAR const char *src = *text;
  size_t len = strcspn(src, ":");

  if (strncmp(src + len, "://", 3) != 0)
    {
      return -EINVAL;
    }

  *text  = src + len + 3;
  *https = len == 5;
  if (len > 6)
    {
      return -E2BIG;
    }

  return len < 4 || len > 5 || strncasecmp(src, "https", len) != 0 ?
         -ENOTSUP : 0;
}

/****************************************************************************
 * Name: parse_server
 *
 * Description:
 *   Take the name and the port, and go to what follows them: a path, a
 *   query, a fragment, or the end.
 *
 *   A user name before the server is an error (RFC 9110 4.2.4), and so is
 *   the port 0.
 *
 * Returned Value:
 *   Zero (OK), 1 if there is no port, or a negated errno value
 *
 ****************************************************************************/

static int parse_server(FAR const char **text,
                        FAR struct wget_server_s *server,
                        FAR uint32_t *port, FAR bool *other_server)
{
  FAR const char *src = *text;
  size_t len = strcspn(src, ":/?#");
  FAR const char *digits;

  if (strcspn(src, " @") < len)
    {
      return -EINVAL;
    }

  if (len >= sizeof(server->hostname))
    {
      return -E2BIG;
    }

  if (strncasecmp(server->hostname, src, len) != 0 ||
      server->hostname[len] != '\0')
    {
      *other_server = true;
    }

  memcpy(server->hostname, src, len);
  server->hostname[len] = '\0';
  src += len;
  if (*src == ':')
    {
      src++;
    }

  /* The port can also be empty (RFC 3986 3.2.3) */

  *port = 0;
  for (digits = src; *src >= '0' && *src <= '9'; src++)
    {
      *port = *port * 10 + (*src - '0');
      if (*port > UINT16_MAX)
        {
          return -EINVAL;
        }
    }

  *text = src;
  if (strchr("/?#", *src) == NULL || (*port == 0 && src != digits))
    {
      return -EINVAL;
    }

  return src == digits;
}

/****************************************************************************
 * Name: parse_rest
 *
 * Description:
 *   What follows the scheme of a URL: the server, the path and the query
 *
 * Returned Value:
 *   As webclient_parse_url()
 *
 ****************************************************************************/

static int parse_rest(FAR const char *text,
                      FAR struct wget_server_s *server,
                      FAR const char **path, FAR bool *other_server)
{
  uint32_t port;
  int ret = parse_server(&text, server, &port, other_server);

  if (ret < 0)
    {
      return ret;
    }

  *path = text + (*text == '/');
  if (ret > 0)
    {
      port = server->https ? 443 : 80;
    }

  if (port != server->port)
    {
      *other_server = true;
    }

  server->port = port;
  return ret;
}

#if CONFIG_WEBCLIENT_MAXREDIRECT > 0
/****************************************************************************
 * Name: remove_dot_segments
 *
 * Description:
 *   Remove the "." and ".." segments of a path that begins with '/', as in
 *   RFC 3986 section 5.2.4.  What follows a '?' does not change.
 *
 ****************************************************************************/

static void remove_dot_segments(FAR char *path)
{
  FAR const char *src = path;
  FAR char *dest = path;

  while (*src == '/')
    {
      size_t len = strcspn(src + 1, "/?");
      bool last = src[len + 1] != '/';

      if (len == 1 && src[1] == '.')
        {
          /* Skip it */
        }
      else if (len == 2 && src[1] == '.' && src[2] == '.')
        {
          /* Also remove the segment before it */

          while (dest > path && *--dest != '/')
            {
            }
        }
      else
        {
          memmove(dest, src, len + 1);
          dest += len + 1;
          last = false;
        }

      src += len + 1;
      if (last)
        {
          /* The result is a directory */

          *dest++ = '/';
        }
    }

  memmove(dest, src, strlen(src) + 1);
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: webclient_parse_url
 *
 * Description:
 *   Take the parts of a URL.
 *
 * Input Parameters:
 *   url          - The URL
 *   server       - The location for the server.  After an error the contents
 *                  are not defined.
 *   path         - The location for the path and the query: the part of
 *                  'url' behind the first '/', for webclient_copy_path()
 *   other_server - Becomes true if this is not the server that was in
 *                  'server' before
 *
 * Returned Value:
 *   Zero (OK), 1 if there is no port, so 'server' has the default one, or a
 *   negated errno value: -EINVAL if this is not a URL, -ENOTSUP if the
 *   scheme is not http or https, or -E2BIG if the scheme or the name of the
 *   server is too long (CONFIG_WEBCLIENT_MAXHOSTNAME)
 *
 ****************************************************************************/

int webclient_parse_url(FAR const char *url,
                        FAR struct wget_server_s *server,
                        FAR const char **path, FAR bool *other_server)
{
  bool https;
  int ret;

  if (has_control(url))
    {
      return -EINVAL;
    }

  ret = parse_scheme(&url, &https);
  if (ret < 0)
    {
      return ret;
    }

  if (https != server->https)
    {
      *other_server = true;
    }

  server->https = https;
  return parse_rest(url, server, path, other_server);
}

#ifdef CONFIG_WEBCLIENT_PROXY
/****************************************************************************
 * Name: webclient_parse_proxy
 *
 * Description:
 *   Take the parts of the URL of a proxy: "http://name:port".  The port is
 *   necessary, because the default is not the same in all HTTP clients (80,
 *   1080, 3128, 8080, ...).
 *
 * Input Parameters:
 *   url   - The URL
 *   proxy - The location for the parts
 *
 * Returned Value:
 *   Zero (OK), -EINVAL if this is not a URL or has no port, -ENOTSUP if it
 *   has a path or another scheme, -E2BIG as webclient_parse_url()
 *
 ****************************************************************************/

int webclient_parse_proxy(FAR const char *url,
                          FAR struct wget_server_s *proxy)
{
  FAR const char *path;
  bool other;
  int ret = webclient_parse_url(url, proxy, &path, &other);

  if (ret != 0)
    {
      return ret < 0 ? ret : -EINVAL;
    }

  return *path != '\0' || proxy->https ? -ENOTSUP : 0;
}
#endif

/****************************************************************************
 * Name: webclient_copy_path
 *
 * Description:
 *   Copy a path and a query for a request.  The fragment is only for the
 *   user, and not a part of the request (RFC 9110 4.2.5).  A request line
 *   has no place for a space (RFC 9112 3.2), so it is encoded.
 *
 * Input Parameters:
 *   dest - The location for the result, a string
 *   size - The size of it, can be zero
 *   src  - The text
 *
 * Returned Value:
 *   The length of the result, or -E2BIG if it does not fit
 *
 ****************************************************************************/

int webclient_copy_path(FAR char *dest, size_t size, FAR const char *src)
{
  size_t len = 0;

  for (; *src != '\0' && *src != '#'; src++)
    {
      FAR const char *text = src;
      size_t n = 1;

      if (*src == ' ')
        {
          text = "%20";
          n    = 3;
        }

      if (len + n >= size)
        {
          return -E2BIG;
        }

      memcpy(dest + len, text, n);
      len += n;
    }

  if (len >= size)
    {
      return -E2BIG;
    }

  dest[len] = '\0';
  return len;
}

#if CONFIG_WEBCLIENT_MAXREDIRECT > 0
/****************************************************************************
 * Name: webclient_follow_location
 *
 * Description:
 *   Replace the server and the path by the ones of a Location header.  Its
 *   value is a URI reference (RFC 9110 section 10.2.2), so it can be
 *   relative to them.
 *
 * Input Parameters:
 *   location     - The value of the header
 *   server       - The server of the request
 *   filename     - The path of the request with its first '/', a buffer with
 *                  CONFIG_WEBCLIENT_MAXFILENAME bytes.  After an error the
 *                  contents of this and of 'server' are not defined.
 *   other_server - Becomes true if the scheme, the name or the port is not
 *                  the same.  Else it does not change, because a redirection
 *                  can also lead back.
 *
 * Returned Value:
 *   Zero (OK), or an error of webclient_parse_url(), or -E2BIG if the path
 *   is too long
 *
 ****************************************************************************/

int webclient_follow_location(FAR const char *location,
                              FAR struct wget_server_s *server,
                              FAR char *filename, FAR bool *other_server)
{
  bool complete = location[strcspn(location, ":/?#")] == ':';
  size_t len;
  int ret;

  if (complete)
    {
      ret = webclient_parse_url(location, server, &location, other_server);
    }
  else if (has_control(location))
    {
      ret = -EINVAL;
    }
  else if (location[0] == '/' && location[1] == '/')
    {
      /* Only the scheme is the same */

      complete = true;
      ret = parse_rest(location + 2, server, &location, other_server);
    }
  else
    {
      ret = 0;
    }

  if (ret < 0)
    {
      return ret;
    }

  /* How much of the path stays? */

  if (complete)
    {
      len = 1;
    }
  else if (location[0] == '/')
    {
      len = 0;
    }
  else if (location[0] == '\0' || location[0] == '#')
    {
      len = strlen(filename);
    }
  else
    {
      len = strcspn(filename, "?");
      if (location[0] != '?')
        {
          while (filename[len - 1] != '/')
            {
              len--;
            }
        }
    }

  ret = webclient_copy_path(filename + len,
                            CONFIG_WEBCLIENT_MAXFILENAME - len, location);
  if (ret < 0)
    {
      return ret;
    }

  if (!complete)
    {
      remove_dot_segments(filename);
    }

  return 0;
}
#endif
