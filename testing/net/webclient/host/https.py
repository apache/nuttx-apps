#!/usr/bin/env python3
############################################################################
# apps/testing/net/webclient/host/https.py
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
"""Run https.c against real servers on this computer.

  https.py PROGRAM DIRECTORY

There is a server with TLS and a trusted certificate, one with another
certificate, one without TLS, and a proxy that can want a password.  The
certificates are made in DIRECTORY.
"""

import http.server
import os
import re
import select
import socket
import ssl
import subprocess
import sys
import threading

LARGE = bytes(i * 7 & 255 for i in range(300001))
PORTS = {}
SEEN = []


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def answer(self, status, body=b"", **headers):
        self.send_response(status)
        for name, value in headers.items():
            self.send_header(name.replace("_", "-"), value)
        if "Transfer_Encoding" not in headers:
            self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length).decode()
        SEEN.append((self.command, self.path, self.headers["Host"], body))
        if self.path == "/hello":
            self.answer(200, b"hello")
        elif self.path == "/large":
            self.answer(200, LARGE)
        elif self.path == "/chunks":
            chunks = b""
            for i in range(0, len(LARGE), 4099):
                part = LARGE[i : i + 4099]
                chunks += b"%x;x=1\r\n%s\r\n" % (len(part), part)
            chunks += b"0\r\nX-End: 1\r\n\r\n"
            self.answer(200, chunks, Transfer_Encoding="chunked")
        elif self.path == "/one":
            long = "y" * 3000
            self.answer(302, b"moved", Location="/x/../two", X_Long=long)
        elif self.path == "/two":
            url = "https://%s/chunks" % self.headers["Host"]
            self.answer(301, Location=url)
        elif self.path == "/plain":
            url = "http://localhost:%d/hello" % PORTS["plain"]
            self.answer(302, Location=url)
        elif self.path == "/post":
            self.answer(303, Location="/hello")
        else:
            self.answer(404, b"no")

    do_POST = do_GET


def certificate(directory, name):
    key = os.path.join(directory, name + ".key")
    pem = os.path.join(directory, name + ".pem")
    subprocess.run(
        "openssl req -x509 -newkey rsa:2048 -nodes -days 30 "
        "-subj /CN=localhost -addext subjectAltName=DNS:localhost".split()
        + ["-keyout", key, "-out", pem],
        check=True,
        stderr=subprocess.DEVNULL,
    )
    return pem, key


def start_server(name, files):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    if files is not None:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(*files)
        server.socket = context.wrap_socket(server.socket, server_side=True)
    PORTS[name] = server.server_address[1]
    threading.Thread(target=server.serve_forever, daemon=True).start()


def tunnel(client, password):
    """One connection to the proxy"""

    request = b""
    while b"\r\n\r\n" not in request:
        data = client.recv(1)
        if not data:
            return
        request += data

    words = request.split()
    SEEN.append((words[0].decode(), words[1].decode(), "", ""))
    if password:
        client.sendall(b"HTTP/1.1 407 Password\r\nContent-Length: 2\r\n\r\nno")
        client.close()
        return

    host, port = words[1].decode().split(":")
    server = socket.create_connection((host, int(port)))
    client.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
    while True:
        for end in select.select([client, server], [], [])[0]:
            try:
                data = end.recv(65536)
            except ConnectionResetError:
                data = b""  # A client that refused the certificate
            if not data:
                client.close()
                server.close()
                return
            (server if end is client else client).sendall(data)


def start_proxy(name, password):
    server = socket.create_server(("127.0.0.1", 0))
    PORTS[name] = server.getsockname()[1]

    def accept():
        while True:
            client = server.accept()[0]
            threading.Thread(
                target=tunnel, args=(client, password), daemon=True
            ).start()

    threading.Thread(target=accept, daemon=True).start()


def main():
    program, directory = sys.argv[1:]
    os.makedirs(directory, exist_ok=True)
    good = certificate(directory, "good")
    start_server("good", good)
    start_server("other", certificate(directory, "other"))
    start_server("plain", None)
    start_proxy("proxy", False)
    start_proxy("locked", True)

    base = "https://localhost:%d" % PORTS["good"]
    failed = 0
    count = 0

    def test(want, status, body, url, proxy, mode, post=None):
        """want: the result, or None for any error"""

        nonlocal failed, count
        count += 1
        SEEN.clear()
        where = "-" if proxy is None else "http://localhost:%d" % PORTS[proxy]
        command = [program, url, where, mode, good[0]]
        run = subprocess.run(
            command + ([post] if post else []), capture_output=True, timeout=60
        )
        text = run.stderr.decode()
        have = re.search(r"result (-?\d+), status (\d+)\n$", text)
        ok = (
            have is not None
            and (int(have[1]) == want or (want is None and have[1][0] == "-"))
            and int(have[2]) == status
            and run.stdout == body
        )
        if ok and proxy == "proxy":
            ok = SEEN[0][0] == "CONNECT"
        if ok and post:
            ok = ("POST", "/post", base[8:], post) in SEEN
            ok = ok and SEEN[-1][0::3] == ("GET", "")
        if not ok:
            failed += 1
            print("FAIL %s %s %s\n%s" % (url, proxy, mode, text))

    for mode in ("block", "nonblock"):
        for proxy in (None, "proxy"):
            test(0, 200, b"hello", base + "/hello", proxy, mode)
            test(0, 200, LARGE, base + "/large", proxy, mode)
            test(0, 200, LARGE, base + "/chunks", proxy, mode)
            test(0, 200, LARGE, base + "/one", proxy, mode)
            test(0, 404, b"no", base + "/none", proxy, mode)
            test(0, 200, b"hello", base + "/post", proxy, mode, "a=1")

            # Another certificate, and another name than in the certificate

            other = "https://localhost:%d/hello" % PORTS["other"]
            test(None, 0, b"", other, proxy, mode)
            name = "https://127.0.0.1:%d/hello" % PORTS["good"]
            test(None, 0, b"", name, proxy, mode)

        test(0, 200, b"hello", base + "/plain", None, mode)
        test(-1, 0, b"", base + "/hello", "locked", mode)

    print("%d requests with TLS, %d failed" % (count, failed))
    return 1 if failed > 0 else 0


if __name__ == "__main__":
    sys.exit(main())
