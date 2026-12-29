/****************************************************************************
 * apps/system/curl/curl_main.c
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

#include <sys/types.h>
#include <sys/stat.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <getopt.h>
#include <fcntl.h>
#include <errno.h>

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
#  include <zlib.h>
#endif

#include "netutils/webclient.h"
#include "netutils/webcommon.h"

#ifdef CONFIG_SYSTEM_CURL_TLS
#  include "curl_tls.h"
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Limit for user-provided -H headers. */

#define CURL_MAX_HEADERS 12

/* Headers that curl adds: Accept-Encoding, Content-Type and
 * Content-Length.
 */

#define CURL_OWN_HEADERS 3

/* Each -F field expands to at most 3 body chunks (part header, content,
 * trailing CRLF), plus one final closing-boundary chunk.  Each -d or
 * --data-urlencode expands to at most 3 too (separator, name, content).
 */

#define CURL_MAX_CHUNKS 25

/* The exit status of -f for an HTTP error, as in curl. */

#define CURL_EXIT_HTTP_ERROR 22

/* The options that only have a long name. */

#define CURL_OPT_DATA_URLENCODE 1
#define CURL_OPT_COMPRESSED     2
#define CURL_OPT_CACERT         3

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* A single piece of the request body. It is either a block of memory
 * (fd < 0, data in "mem") or the contents of an open file (fd >= 0).
 */

struct curl_chunk_s
{
  int             fd;    /* >= 0: read from this file; < 0: use "mem"  */
  FAR const char *mem;   /* The data                                   */
  FAR char       *alloc; /* Heap buffer to free on cleanup, or NULL    */
  size_t          len;   /* Total number of bytes in this chunk        */
  size_t          off;   /* Bytes already consumed                     */
};

/* The full request body, streamed chunk by chunk. */

struct curl_body_s
{
  struct curl_chunk_s chunks[CURL_MAX_CHUNKS];
  unsigned int nchunks;
  unsigned int cur;
};

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
/* The state of the decompression of the response body. */

struct curl_gzip_s
{
  z_stream zs;
  bool     done;
  char     out[CONFIG_SYSTEM_CURL_BUFFERSIZE];
};
#endif

/* The state of a transfer. */

struct curl_s
{
  struct webclient_context ctx;
  struct curl_body_s body;
  FAR const char *headers[CURL_MAX_HEADERS + CURL_OWN_HEADERS];
  unsigned int nheaders;     /* Headers that do not describe the body  */
  FAR const char *outfile;   /* -o file, opened when the first data comes */
  int  fd;                   /* < 0: -o file not opened yet            */
  bool custom;               /* -X                                     */
  bool fail;                 /* -f                                     */
  bool follow;               /* -L                                     */
  bool head;                 /* -I                                     */
  bool include;              /* -i, -I                                 */
  bool upload;               /* -T                                     */
  bool silent;               /* -s                                     */
  bool verbose;              /* -v                                     */
#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
  bool compressed;           /* --compressed                           */
  FAR struct curl_gzip_s *gzip;
#endif
#ifdef CONFIG_SYSTEM_CURL_TLS
  FAR const char *cafile;
  FAR struct curl_tls_s *tls;
#endif
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: curl_add_chunk
 *
 * Description:
 *   Append a chunk of an open file (fd >= 0) or of memory. The body takes
 *   ownership of the descriptor and of the heap buffer "alloc" (or NULL),
 *   also on errors.
 *
 ****************************************************************************/

static int curl_add_chunk(FAR struct curl_body_s *body, int fd,
                          FAR const char *mem, FAR char *alloc, size_t len)
{
  FAR struct curl_chunk_s *c;

  if (body->nchunks >= CURL_MAX_CHUNKS)
    {
      fprintf(stderr, "curl: too many -d or -F options\n");
      if (fd >= 0)
        {
          close(fd);
        }

      free(alloc);
      return -ENOSPC;
    }

  c = &body->chunks[body->nchunks++];
  c->fd    = fd;
  c->mem   = mem;
  c->alloc = alloc;
  c->len   = len;
  c->off   = 0;
  return OK;
}

/****************************************************************************
 * Name: curl_add_str
 *
 * Description:
 *   Append a string that is valid until the end of the transfer.
 *
 ****************************************************************************/

static int curl_add_str(FAR struct curl_body_s *body, FAR const char *str)
{
  return curl_add_chunk(body, -1, str, NULL, strlen(str));
}

/****************************************************************************
 * Name: curl_open
 *
 * Description:
 *   Open a file to send and get its size.
 *
 ****************************************************************************/

static int curl_open(FAR const char *path, FAR size_t *size)
{
  struct stat st;
  int errcode;
  int fd;

  *size = 0;
  fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd >= 0 && fstat(fd, &st) >= 0)
    {
      *size = st.st_size;
      return fd;
    }

  errcode = errno;
  fprintf(stderr, "curl: cannot open '%s': %d\n", path, errcode);
  if (fd >= 0)
    {
      close(fd);
    }

  return -errcode;
}

/****************************************************************************
 * Name: curl_add_file
 *
 * Description:
 *   Append the contents of a file, which is read during the transfer.
 *
 ****************************************************************************/

static int curl_add_file(FAR struct curl_body_s *body, FAR const char *path)
{
  size_t size;
  int fd = curl_open(path, &size);

  return fd < 0 ? fd : curl_add_chunk(body, fd, NULL, NULL, size);
}

/****************************************************************************
 * Name: curl_urlencode
 *
 * Description:
 *   Percent-encode data. A space becomes "+" in a form and "%20" in a URL.
 *
 * Returned Value:
 *   An allocated string, or NULL.
 *
 ****************************************************************************/

static FAR char *curl_urlencode(FAR const char *data, size_t len, bool form)
{
  static const char hex[] = "0123456789ABCDEF";
  FAR char *str = malloc(3 * len + 1);
  FAR char *dest = str;

  if (str == NULL)
    {
      fprintf(stderr, "curl: out of memory\n");
      return NULL;
    }

  for (; len > 0; len--)
    {
      unsigned char c = *data++;

      if (isalnum(c) || (c != '\0' && strchr("-._~", c) != NULL))
        {
          *dest++ = c;
        }
      else if (c == ' ' && form)
        {
          *dest++ = '+';
        }
      else
        {
          *dest++ = '%';
          *dest++ = hex[c >> 4];
          *dest++ = hex[c & 15];
        }
    }

  *dest = '\0';
  return str;
}

/****************************************************************************
 * Name: curl_add_data
 *
 * Description:
 *   Append the data of a -d option, which is the data or @path.
 *
 ****************************************************************************/

static int curl_add_data(FAR struct curl_body_s *body, FAR const char *data)
{
  if (body->nchunks > 0)
    {
      int ret = curl_add_str(body, "&");

      if (ret < 0)
        {
          return ret;
        }
    }

  return data[0] == '@' ? curl_add_file(body, data + 1) :
                          curl_add_str(body, data);
}

/****************************************************************************
 * Name: curl_add_urlencode
 *
 * Description:
 *   Append the data of a --data-urlencode option: "content", "=content",
 *   "name=content", "@path" or "name@path". Only the content is encoded.
 *
 ****************************************************************************/

static int curl_add_urlencode(FAR struct curl_body_s *body,
                              FAR const char *data)
{
  FAR const char *content = strchr(data, '=');
  FAR const char *name = "";
  FAR char *buf = NULL;
  FAR char *str;
  size_t namelen = 0;
  size_t len;
  int ret;

  if (content == NULL)
    {
      content = strchr(data, '@');
    }

  if (content == NULL)
    {
      content = data;
      len = strlen(data);
    }
  else
    {
      if (content > data)
        {
          /* The name keeps its "=", which is after it in both forms */

          name = data;
          namelen = content - data;
        }

      if (*content++ == '=')
        {
          len = strlen(content);
        }
      else
        {
          size_t n = 0;
          int fd = curl_open(content, &len);

          if (fd < 0)
            {
              return fd;
            }

          buf = malloc(len + 1);
          while (buf != NULL && n < len)
            {
              ssize_t nread = read(fd, buf + n, len - n);

              if (nread <= 0)
                {
                  break;
                }

              n += nread;
            }

          close(fd);
          if (buf == NULL || n < len)
            {
              fprintf(stderr, "curl: cannot read '%s'\n", content);
              free(buf);
              return -EIO;
            }

          content = buf;
        }
    }

  str = curl_urlencode(content, len, true);
  free(buf);
  if (str == NULL)
    {
      return -ENOMEM;
    }

  /* The separator and the name are one chunk */

  if (body->nchunks > 0 || namelen > 0)
    {
      FAR char *sep;

      ret = asprintf(&sep, "%s%.*s%s", body->nchunks > 0 ? "&" : "",
                     (int)namelen, name, namelen > 0 ? "=" : "");
      if (ret >= 0)
        {
          ret = curl_add_chunk(body, -1, sep, sep, ret);
        }

      if (ret < 0)
        {
          free(str);
          return ret;
        }
    }

  return curl_add_chunk(body, -1, str, str, strlen(str));
}

/****************************************************************************
 * Name: curl_basename
 *
 * Description:
 *   The name of a file, as in basename(), which can change its argument.
 *
 ****************************************************************************/

static FAR const char *curl_basename(FAR const char *path)
{
  FAR const char *slash = strrchr(path, '/');

  return slash != NULL ? slash + 1 : path;
}

/****************************************************************************
 * Name: curl_add_form
 *
 * Description:
 *   Parse a single -F "name=value" or -F "name=@path[;type=mime]" spec and
 *   append the corresponding multipart chunks to the body.
 *
 ****************************************************************************/

static int curl_add_form(FAR struct curl_body_s *body,
                         FAR const char *boundary, FAR const char *spec)
{
  FAR const char *value = strchr(spec, '=');
  FAR char *path = NULL;
  FAR char *hdr;
  int namelen;
  int ret;

  if (value == NULL)
    {
      fprintf(stderr, "curl: bad -F spec '%s' (want name=value)\n", spec);
      return -EINVAL;
    }

  namelen = value++ - spec;
  if (value[0] == '@')
    {
      /* File upload: name=@path[;type=mime] */

      FAR const char *mime;
      FAR char *type;

      path = strdup(value + 1);
      if (path == NULL)
        {
          return -ENOMEM;
        }

      type = strstr(path, ";type=");
      if (type != NULL)
        {
          *type = '\0';
          mime = type + 6;
        }
      else
        {
          mime = webcommon_mimetype(path);
        }

      ret = asprintf(&hdr,
                     "--%s\r\n"
                     "Content-Disposition: form-data; name=\"%.*s\"; "
                     "filename=\"%s\"\r\n"
                     "Content-Type: %s\r\n\r\n",
                     boundary, namelen, spec, curl_basename(path), mime);
    }
  else
    {
      /* Plain text field: name=value */

      ret = asprintf(&hdr,
                     "--%s\r\n"
                     "Content-Disposition: form-data; name=\"%.*s\"\r\n\r\n",
                     boundary, namelen, spec);
    }

  if (ret >= 0)
    {
      ret = curl_add_chunk(body, -1, hdr, hdr, ret);
    }

  if (ret >= 0)
    {
      ret = path != NULL ? curl_add_file(body, path) :
                           curl_add_str(body, value);
    }

  free(path);

  /* Trailing CRLF that terminates this part's content. */

  return ret < 0 ? ret : curl_add_str(body, "\r\n");
}

/****************************************************************************
 * Name: curl_body_cleanup
 ****************************************************************************/

static void curl_body_cleanup(FAR struct curl_body_s *body)
{
  unsigned int i;

  for (i = 0; i < body->nchunks; i++)
    {
      FAR struct curl_chunk_s *c = &body->chunks[i];

      if (c->fd >= 0)
        {
          close(c->fd);
        }

      free(c->alloc);
    }

  body->nchunks = 0;
}

/****************************************************************************
 * Name: curl_body_total
 ****************************************************************************/

static size_t curl_body_total(FAR const struct curl_body_s *body)
{
  size_t total = 0;
  unsigned int i;

  for (i = 0; i < body->nchunks; i++)
    {
      total += body->chunks[i].len;
    }

  return total;
}

/****************************************************************************
 * Name: curl_body_rewind
 *
 * Description:
 *   Go back to the start of the body, to send it again.
 *
 ****************************************************************************/

static int curl_body_rewind(FAR struct curl_body_s *body)
{
  unsigned int i;

  for (i = 0; i < body->nchunks; i++)
    {
      FAR struct curl_chunk_s *c = &body->chunks[i];

      if (c->fd >= 0 && lseek(c->fd, 0, SEEK_SET) < 0)
        {
          return -errno;
        }

      c->off = 0;
    }

  body->cur = 0;
  return OK;
}

/****************************************************************************
 * Name: curl_body_callback
 *
 * Description:
 *   webclient request-body provider. Fills "buffer" with up to *sizep bytes
 *   pulled sequentially from the chunk list. Called repeatedly by webclient
 *   until exactly bodylen bytes have been produced.
 *
 ****************************************************************************/

static int curl_body_callback(FAR void *buffer, FAR size_t *sizep,
                              FAR const void * FAR *datap, size_t reqsize,
                              FAR void *arg)
{
  FAR struct curl_s *curl = arg;
  FAR struct curl_body_s *body = &curl->body;
  FAR char *out = buffer;
  size_t cap = *sizep;
  size_t done = 0;

  UNUSED(reqsize);
  UNUSED(datap);

  while (done < cap && body->cur < body->nchunks)
    {
      FAR struct curl_chunk_s *c = &body->chunks[body->cur];
      size_t remain = c->len - c->off;
      size_t want;

      if (remain == 0)
        {
          body->cur++;
          continue;
        }

      want = cap - done;
      if (want > remain)
        {
          want = remain;
        }

      if (c->fd < 0)
        {
          memcpy(out + done, c->mem + c->off, want);
          c->off += want;
          done   += want;
        }
      else
        {
          ssize_t n = read(c->fd, out + done, want);

          if (n < 0)
            {
              return -errno;
            }

          if (n == 0)
            {
              /* Short file: the pre-computed Content-Length can no longer
               * be honoured, so fail rather than send a truncated body.
               */

              return -EIO;
            }

          c->off += n;
          done   += n;
        }
    }

  *sizep = done;
  return OK;
}

/****************************************************************************
 * Name: curl_write
 *
 * Description:
 *   Write to the destination: stdout or the -o file.  Like curl, the -o file
 *   is created when the first data arrives: a request that fails before that
 *   (no connection, certificate refused) leaves an existing file alone.
 *
 ****************************************************************************/

static int curl_write(FAR struct curl_s *curl, FAR const char *data,
                      size_t len)
{
  if (curl->fd < 0)
    {
      curl->fd = open(curl->outfile,
                      O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
      if (curl->fd < 0)
        {
          int errcode = errno;

          fprintf(stderr, "curl: cannot open '%s': %d\n", curl->outfile,
                  errcode);
          return -errcode;
        }
    }

  while (len > 0)
    {
      ssize_t n = write(curl->fd, data, len);

      if (n <= 0)
        {
          return n < 0 ? -errno : -EIO;
        }

      data += n;
      len  -= n;
    }

  return OK;
}

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
/****************************************************************************
 * Name: curl_gzip_end
 ****************************************************************************/

static void curl_gzip_end(FAR struct curl_s *curl)
{
  if (curl->gzip != NULL)
    {
      inflateEnd(&curl->gzip->zs);
      free(curl->gzip);
      curl->gzip = NULL;
    }
}

/****************************************************************************
 * Name: curl_gzip_begin
 ****************************************************************************/

static int curl_gzip_begin(FAR struct curl_s *curl)
{
  if (curl->gzip != NULL)
    {
      return OK;
    }

  curl->gzip = calloc(1, sizeof(*curl->gzip));
  if (curl->gzip == NULL)
    {
      return -ENOMEM;
    }

  /* 16: only the gzip format */

  if (inflateInit2(&curl->gzip->zs, 16 + CONFIG_LIB_ZLIB_MAX_WBITS) != Z_OK)
    {
      free(curl->gzip);
      curl->gzip = NULL;
      return -ENOMEM;
    }

  return OK;
}

/****************************************************************************
 * Name: curl_gzip_write
 ****************************************************************************/

static int curl_gzip_write(FAR struct curl_s *curl, FAR char *data,
                           size_t len)
{
  FAR struct curl_gzip_s *gzip = curl->gzip;
  int ret;

  gzip->zs.next_in  = (FAR unsigned char *)data;
  gzip->zs.avail_in = len;

  /* A full output buffer can leave more data inside of zlib */

  do
    {
      if (gzip->done)
        {
          break;
        }

      gzip->zs.next_out  = (FAR unsigned char *)gzip->out;
      gzip->zs.avail_out = sizeof(gzip->out);
      ret = inflate(&gzip->zs, Z_NO_FLUSH);
      if (ret == Z_STREAM_END)
        {
          gzip->done = true;
        }
      else if (ret != Z_OK && ret != Z_BUF_ERROR)
        {
          if (!curl->silent)
            {
              fprintf(stderr, "curl: cannot decompress the body: %d\n",
                      ret);
            }

          return ret == Z_MEM_ERROR ? -ENOMEM : -EBADMSG;
        }

      ret = curl_write(curl, gzip->out,
                       sizeof(gzip->out) - gzip->zs.avail_out);
      if (ret < 0)
        {
          return ret;
        }
    }
  while (gzip->zs.avail_in > 0 || gzip->zs.avail_out == 0);

  return OK;
}
#endif /* CONFIG_SYSTEM_CURL_COMPRESSED */

/****************************************************************************
 * Name: curl_sink_callback
 *
 * Description:
 *   webclient response-body consumer.
 *
 ****************************************************************************/

static int curl_sink_callback(FAR char **buffer, int offset, int datend,
                              FAR int *buflen, FAR void *arg)
{
  FAR struct curl_s *curl = arg;

  if (curl->fail && curl->ctx.http_status >= 400)
    {
      /* Nobody wants the rest of the body */

      return -ECANCELED;
    }

  if (curl->head)
    {
      return OK;
    }

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
  if (curl->gzip != NULL)
    {
      return curl_gzip_write(curl, *buffer + offset, datend - offset);
    }
#endif

  return curl_write(curl, *buffer + offset, datend - offset);
}

#ifdef CONFIG_SYSTEM_CURL_TLS
/****************************************************************************
 * Name: curl_start_tls
 *
 * Description:
 *   Load the CA certificates, before the first https:// request.
 *
 ****************************************************************************/

static int curl_start_tls(FAR struct curl_s *curl)
{
  if (curl->tls != NULL)
    {
      return OK;
    }

  curl->tls = malloc(sizeof(*curl->tls));
  if (curl->tls == NULL)
    {
      fprintf(stderr, "curl: out of memory\n");
      return -ENOMEM;
    }

  curl->tls->silent = curl->silent;
  curl->ctx.tls_ctx = curl->tls;
  return curl_tls_init(curl->tls, curl->cafile);
}
#endif

#if defined(CONFIG_SYSTEM_CURL_COMPRESSED) || \
    defined(CONFIG_SYSTEM_CURL_TLS)
/****************************************************************************
 * Name: curl_header_value
 *
 * Description:
 *   Get the value of a header line, if it has this name.
 *
 ****************************************************************************/

static FAR const char *curl_header_value(FAR const char *line,
                                         FAR const char *name)
{
  size_t len = strlen(name);

  if (strncasecmp(line, name, len) != 0)
    {
      return NULL;
    }

  line += len;
  return line + strspn(line, " \t");
}
#endif

/****************************************************************************
 * Name: curl_redirect
 *
 * Description:
 *   Prepare the request that follows a redirect, as curl does: a POST
 *   becomes a GET without a body, except for 307 and 308, and so does any
 *   request after a 303.  -X only keeps the method.
 *
 ****************************************************************************/

static int curl_redirect(FAR struct curl_s *curl)
{
  FAR struct webclient_context *ctx = &curl->ctx;
  unsigned int status = ctx->http_status;

  if (!curl->head &&
      (status == 303 ||
       ((status == 301 || status == 302) && !curl->upload)))
    {
      if (!curl->custom)
        {
          ctx->method = "GET";
        }

      ctx->nheaders = curl->nheaders;
      ctx->bodylen  = 0;
    }

  return curl_body_rewind(&curl->body);
}

/****************************************************************************
 * Name: curl_header_callback
 *
 * Description:
 *   Called for the status line, each header line and the empty line at the
 *   end of them.
 *
 ****************************************************************************/

static int curl_header_callback(FAR const char *line, bool truncated,
                                FAR void *arg)
{
  FAR struct curl_s *curl = arg;
#if defined(CONFIG_SYSTEM_CURL_COMPRESSED) || \
    defined(CONFIG_SYSTEM_CURL_TLS)
  FAR const char *value;
#endif
  int ret = OK;

  if (curl->verbose)
    {
      fprintf(stderr, "< %s\n", line);
    }

  if (curl->include)
    {
      ret = curl_write(curl, line, strlen(line));
      if (ret >= 0)
        {
          ret = curl_write(curl, "\r\n", 2);
        }
    }

  if (ret < 0)
    {
      return ret;
    }

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
  if (curl->compressed)
    {
      value = curl_header_value(line, "Content-Encoding:");
      if (value != NULL && strcasecmp(value, "gzip") == 0)
        {
          ret = curl_gzip_begin(curl);
          if (ret < 0)
            {
              return ret;
            }
        }
    }
#endif

  if (!curl->follow || curl->ctx.http_status / 100 != 3)
    {
      return OK;
    }

#ifdef CONFIG_SYSTEM_CURL_TLS
  value = curl_header_value(line, "Location:");
  if (value != NULL && strncasecmp(value, "https:", 6) == 0)
    {
      return curl_start_tls(curl);
    }
#endif

  if (line[0] == '\0')
    {
#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
      curl_gzip_end(curl);
#endif
      return curl_redirect(curl);
    }

  return OK;
}

/****************************************************************************
 * Name: curl_usage
 ****************************************************************************/

static void curl_usage(FAR const char *progname)
{
  fprintf(stderr,
    "Usage: %s [options] <url>\n"
    "  -X <method>        HTTP method (default GET, or as the options\n"
    "                     below say).\n"
    "  -d <data>          Request body. Use -d @file to read from a file.\n"
    "                     Repeatable, joined with \"&\". Implies POST.\n"
    "  --data-binary <d>  Same as -d.\n"
    "  --data-urlencode <d>  Like -d, but encodes the data: content,\n"
    "                     name=content, @file or name@file.\n"
    "  -F <name=content>  multipart/form-data field. Use name=@file to\n"
    "                     upload a file. Repeatable. Implies POST.\n"
    "  -T <file>          Upload a file with PUT. A URL that ends with /\n"
    "                     gets the name of the file.\n"
    "  -H <header>        Add a request header. Repeatable.\n"
    "  -L                 Follow redirects.\n"
    "  -I                 Only get the headers (HEAD).\n"
    "  -i                 Write the response headers before the body.\n"
#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
    "  --compressed       Ask for a gzip response and decompress it.\n"
#endif
    "  -o <file>          Write response to <file> instead of stdout.\n"
    "  -f                 Fail without a body, with exit status 22, if the\n"
    "                     HTTP status is 400 or more.\n"
    "  -s                 Silent: do not print the status nor the errors\n"
    "                     of the transfer.\n"
    "  -v                 Verbose: print the headers to stderr.\n"
#ifdef CONFIG_SYSTEM_CURL_TLS
    "  --cacert <file>    CA certificate(s) that sign the server\n"
    "                     certificate (PEM or DER), in a ROMFS or\n"
    "                     CROMFS file system. Default:\n"
    "                     " CONFIG_SYSTEM_CURL_CAFILE "\n"
#endif
    "  -h                 Show this help.\n"
    "\n"
#ifdef CONFIG_SYSTEM_CURL_TLS
    "http:// and https:// URLs. For https:// the server certificate is\n"
    "always verified (CA, validity dates and host name).\n"
#else
    "Only http:// URLs are supported (no HTTPS).\n"
#endif
    "A scheme-less URL such as host:port/path is treated as\n"
    "http://host:port/path.\n",
    progname);
}

/****************************************************************************
 * Name: curl_make_url
 *
 * Description:
 *   Complete the URL: the default scheme and, for -T, the name of the file.
 *
 * Returned Value:
 *   An allocated string, or NULL.
 *
 ****************************************************************************/

static FAR char *curl_make_url(FAR const char *url, FAR const char *upload)
{
  FAR const char *scheme = "http://";
  FAR const char *slash = "";
  FAR const char *host = strstr(url, "://");
  FAR char *name = NULL;
  FAR char *ret;

  if (host != NULL)
    {
      scheme = "";
      host += 3;
    }
  else
    {
      host = url;
    }

  if (upload != NULL && strchr(host, '?') == NULL)
    {
      FAR const char *last = strrchr(host, '/');

      if (last == NULL)
        {
          slash = "/";
        }

      if (last == NULL || last[1] == '\0')
        {
          upload = curl_basename(upload);
          name = curl_urlencode(upload, strlen(upload), false);
          if (name == NULL)
            {
              return NULL;
            }
        }
    }

  if (asprintf(&ret, "%s%s%s%s", scheme, url, slash,
               name != NULL ? name : "") < 0)
    {
      fprintf(stderr, "curl: out of memory\n");
      ret = NULL;
    }

  free(name);
  return ret;
}

/****************************************************************************
 * Name: curl_transfer
 *
 * Description:
 *   Run the request and finish the -o file.
 *
 * Returned Value:
 *   The exit status of the command.
 *
 ****************************************************************************/

static int curl_transfer(FAR struct curl_s *curl)
{
  FAR struct webclient_context *ctx = &curl->ctx;
  struct stat st;
  bool failed;
  int ret;

  ret = webclient_perform(ctx);
  failed = curl->fail && ctx->http_status >= 400;

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
  if (ret >= 0 && curl->gzip != NULL && !curl->gzip->done &&
      curl->gzip->zs.total_in > 0)
    {
      if (!curl->silent)
        {
          fprintf(stderr, "curl: the compressed body is not complete\n");
        }

      ret = -EBADMSG;
    }
#endif

  if (!curl->silent)
    {
      if (ret < 0 && !failed)
        {
          fprintf(stderr, "curl: request failed: %d\n", ret);
        }
      else
        {
          fprintf(stderr, "curl: HTTP %u\n", ctx->http_status);
        }
    }

  if (curl->outfile != NULL)
    {
      if (curl->fd < 0 && ret >= 0 && !failed)
        {
          /* Empty body: create the empty file, as curl does. */

          ret = curl_write(curl, NULL, 0);
        }

      if (curl->fd >= 0)
        {
          /* Do not leave a partial file behind a failed transfer. */

          if (ret < 0 && !failed && fstat(curl->fd, &st) == 0 &&
              S_ISREG(st.st_mode))
            {
              unlink(curl->outfile);
            }

          close(curl->fd);
        }
    }

  if (failed)
    {
      return CURL_EXIT_HTTP_ERROR;
    }

  return ret < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  static const struct option long_options[] =
  {
    {"data",           required_argument, NULL, 'd'},
    {"data-binary",    required_argument, NULL, 'd'},
    {"data-urlencode", required_argument, NULL, CURL_OPT_DATA_URLENCODE},
    {"form",           required_argument, NULL, 'F'},
    {"upload-file",    required_argument, NULL, 'T'},
    {"header",         required_argument, NULL, 'H'},
    {"request",        required_argument, NULL, 'X'},
    {"output",         required_argument, NULL, 'o'},
    {"location",       no_argument,       NULL, 'L'},
    {"head",           no_argument,       NULL, 'I'},
    {"include",        no_argument,       NULL, 'i'},
    {"fail",           no_argument,       NULL, 'f'},
    {"silent",         no_argument,       NULL, 's'},
    {"verbose",        no_argument,       NULL, 'v'},
    {"help",           no_argument,       NULL, 'h'},
#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
    {"compressed",     no_argument,       NULL, CURL_OPT_COMPRESSED},
#endif
#ifdef CONFIG_SYSTEM_CURL_TLS
    {"cacert",         required_argument, NULL, CURL_OPT_CACERT},
#endif
    {NULL,             0,                 NULL, 0}
  };

  FAR const char *progname = argv[0];
  FAR const char *rawurl = NULL;
  FAR const char *upload = NULL;
  FAR const char *method = NULL;
  FAR struct curl_s *curl;
  FAR char *buffer = NULL;
  FAR char *url = NULL;
  bool have_ctype = false;
  char boundary[32];

  /* Sized so the compiler can prove that snprintf() never truncates. */

  char ctype[sizeof("Content-Type: multipart/form-data; boundary=") +
             sizeof(boundary)];
  unsigned int nheaders;
  unsigned int i;
  int exitcode = EXIT_FAILURE;
  int body = 0;  /* The option that gives the request body */
  int opt;
  int ret;

  curl = calloc(1, sizeof(*curl));
  if (curl == NULL)
    {
      fprintf(stderr, "curl: out of memory\n");
      return EXIT_FAILURE;
    }

  webclient_set_defaults(&curl->ctx);
#ifdef CONFIG_SYSTEM_CURL_TLS
  curl->cafile = CONFIG_SYSTEM_CURL_CAFILE;
#endif
  snprintf(boundary, sizeof(boundary), "----NuttXCurl%08x", getpid());

  for (; ; )
    {
      ret = OK;
      opt = getopt_long(argc, argv, "X:d:F:T:H:o:LIifsvh", long_options,
                        NULL);
      if (opt == ERROR)
        {
          if (optind >= argc)
            {
              break;
            }

          if (rawurl != NULL)
            {
              fprintf(stderr, "curl: only one URL is possible\n");
              goto errout;
            }

          /* getopt_long() stops at the URL.  Start it again with the URL in
           * the place of the program name, for the options after it.
           */

          rawurl = argv[optind];
          argc  -= optind;
          argv  += optind;
          continue;
        }

      switch (opt)
        {
          case 'd':
          case CURL_OPT_DATA_URLENCODE:
          case 'F':
          case 'T':
            if (body != 0 &&
                body != (opt == CURL_OPT_DATA_URLENCODE ? 'd' : opt))
              {
                fprintf(stderr,
                        "curl: only one of -d, -F and -T is possible\n");
                goto errout;
              }

            body = opt == CURL_OPT_DATA_URLENCODE ? 'd' : opt;
            if (opt == 'd')
              {
                ret = curl_add_data(&curl->body, optarg);
              }
            else if (opt == 'F')
              {
                ret = curl_add_form(&curl->body, boundary, optarg);
              }
            else if (opt == 'T')
              {
                if (upload != NULL)
                  {
                    fprintf(stderr, "curl: only one -T is possible\n");
                    goto errout;
                  }

                upload = optarg;
                ret = curl_add_file(&curl->body, optarg);
              }
            else
              {
                ret = curl_add_urlencode(&curl->body, optarg);
              }
            break;

          case 'X':
            method = optarg;
            curl->custom = true;
            break;

          case 'H':
            if (curl->nheaders >= CURL_MAX_HEADERS)
              {
                fprintf(stderr, "curl: too many -H headers (max %d)\n",
                        CURL_MAX_HEADERS);
                goto errout;
              }

            if (strncasecmp(optarg, "Content-Type:", 13) == 0)
              {
                have_ctype = true;
              }

            curl->headers[curl->nheaders++] = optarg;
            break;

          case 'o':
            curl->outfile = optarg;
            break;

          case 'L':
            curl->follow = true;
            break;

          case 'I':
            curl->head = true;
            curl->include = true;
            break;

          case 'i':
            curl->include = true;
            break;

          case 'f':
            curl->fail = true;
            break;

          case 's':
            curl->silent = true;
            break;

          case 'v':
            curl->verbose = true;
            break;

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
          case CURL_OPT_COMPRESSED:
            curl->compressed = true;
            break;
#endif

#ifdef CONFIG_SYSTEM_CURL_TLS
          case CURL_OPT_CACERT:
            curl->cafile = optarg;
            break;
#endif

          case 'h':
            curl_usage(progname);
            exitcode = EXIT_SUCCESS;
            goto errout;

          default:
            curl_usage(progname);
            goto errout;
        }

      if (ret < 0)
        {
          goto errout;
        }
    }

  if (rawurl == NULL)
    {
      fprintf(stderr, "curl: missing URL\n");
      curl_usage(progname);
      goto errout;
    }

  if (curl->head && body != 0)
    {
      fprintf(stderr, "curl: -I cannot have a request body\n");
      goto errout;
    }

  url = curl_make_url(rawurl, upload);
  if (url == NULL)
    {
      goto errout;
    }

  if (method == NULL)
    {
      method = curl->head ? "HEAD" : body == 0 ? "GET" :
               body == 'T' ? "PUT" : "POST";
    }

  /* The headers of curl.  Those that describe the body are the last ones:
   * a redirect can remove them.
   */

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
  if (curl->compressed)
    {
      curl->headers[curl->nheaders++] = "Accept-Encoding: gzip";
    }
#endif

  nheaders = curl->nheaders;
  if (body == 'F')
    {
      FAR char *end;

      ret = asprintf(&end, "--%s--\r\n", boundary);
      if (ret < 0 ||
          curl_add_chunk(&curl->body, -1, end, end, ret) < 0)
        {
          goto errout;
        }

      snprintf(ctype, sizeof(ctype),
               "Content-Type: multipart/form-data; boundary=%s", boundary);
    }

  if ((body == 'F' || body == 'd') && !have_ctype)
    {
      /* curl adds a form Content-Type by default for -d without an explicit
       * one. JSON callers are expected to pass -H "Content-Type: ...".
       */

      curl->headers[nheaders++] = body == 'F' ? ctype :
        "Content-Type: application/x-www-form-urlencoded";
    }

  curl->ctx.bodylen = curl_body_total(&curl->body);
  if (body != 0 && curl->ctx.bodylen == 0)
    {
      /* webclient has no header for an empty body */

      curl->headers[nheaders++] = "Content-Length: 0";
    }

  buffer = malloc(CONFIG_SYSTEM_CURL_BUFFERSIZE);
  if (buffer == NULL)
    {
      fprintf(stderr, "curl: out of memory\n");
      goto errout;
    }

  /* Assemble the request. */

  curl->upload                = body == 'T';
  curl->fd                    = curl->outfile != NULL ? -1 : STDOUT_FILENO;
  curl->ctx.flags             = WEBCLIENT_FLAG_ALL_HEADERS |
                                (curl->follow ? 0 :
                                 WEBCLIENT_FLAG_NO_REDIRECT);
  curl->ctx.method            = method;
  curl->ctx.url               = url;
  curl->ctx.buffer            = buffer;
  curl->ctx.buflen            = CONFIG_SYSTEM_CURL_BUFFERSIZE;
  curl->ctx.headers           = curl->headers;
  curl->ctx.nheaders          = nheaders;
  curl->ctx.header_callback   = curl_header_callback;
  curl->ctx.header_callback_arg = curl;
  curl->ctx.sink_callback     = curl_sink_callback;
  curl->ctx.sink_callback_arg = curl;
  curl->ctx.body_callback     = curl_body_callback;
  curl->ctx.body_callback_arg = curl;

  /* https:// needs the CA certificates before anything is written. */

#ifdef CONFIG_SYSTEM_CURL_TLS
  curl->ctx.tls_ops = &g_curl_tls_ops;
  if (strncasecmp(url, "https://", 8) == 0 && curl_start_tls(curl) < 0)
    {
      goto errout;
    }
#else
  if (strncasecmp(url, "https://", 8) == 0)
    {
      fprintf(stderr, "curl: built without HTTPS (CONFIG_SYSTEM_CURL_TLS)"
                      "\n");
      goto errout;
    }
#endif

  if (curl->verbose)
    {
      fprintf(stderr, "> %s %s\n", method, url);
      for (i = 0; i < nheaders; i++)
        {
          fprintf(stderr, "> %s\n", curl->headers[i]);
        }
    }

  exitcode = curl_transfer(curl);

errout:
#ifdef CONFIG_SYSTEM_CURL_TLS
  if (curl->tls != NULL)
    {
      curl_tls_free(curl->tls);
      free(curl->tls);
    }
#endif

#ifdef CONFIG_SYSTEM_CURL_COMPRESSED
  curl_gzip_end(curl);
#endif
  curl_body_cleanup(&curl->body);
  free(buffer);
  free(url);
  free(curl);
  return exitcode;
}
