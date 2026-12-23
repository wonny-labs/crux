#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""A client for the adapter on the real Zephyr server, on native_sim over plain HTTP on loopback.

Each case runs against the real server's resource matching, holders and timers, and on the host's TCP
stack through the native socket offload. So the behaviour is the server's, while the timings are not
device evidence: they come from an emulated container on a loaded machine, with shortened settings
(see prj.conf). Measurements are printed as one JSON object, and bounds here allow for that.

    test_driver.py <zephyr.exe> [--results file] [--only name,name]
    test_driver.py <zephyr.exe> --expect-start-refused [--results file]
"""
import argparse
import contextlib
import json
import pathlib
import socket
import ssl
import struct
import subprocess
import sys
import threading
import time

HOST = "127.0.0.1"
PORT = 18184
INACTIVITY_S = 3.0
DEADLINE_S = 2.0
HEADER_DEADLINE_S = 2.0
SEND_TIMEOUT_S = 0.5
RESPONSE_DEADLINE_S = 1.5
# Allowance for scheduling in an emulated container.
SLACK_S = 1.5
# The most sends of one small response: at Zephyr v4.4.2 the status line, three sends per header, an end
# of headers, then a chunk's three sends and the terminator. Each can wait out the send timeout on one
# callback. Zephyr v4.5.0 assembles the header block in a 128-byte buffer, sends each full buffer, and
# passes the rest with the chunk and the terminator in one sendmsg(), so it makes fewer sends; the bound
# stays the v4.4.2 count.
SENDS_PER_RESPONSE = 1 + 3 * 5 + 1 + 3 + 1
STALL_BOUND_S = RESPONSE_DEADLINE_S + SENDS_PER_RESPONSE * SEND_TIMEOUT_S + SLACK_S
# The fewest sends of a small /api/v1/status response at Zephyr v4.5.0: one full header buffer and one
# sendmsg() with the rest. A silent reader must see at least these wait.
SENDS_OF_A_SMALL_RESPONSE = 2
# Of the sizes tried, this one leaves room for a small send while free space stays too low for POLLOUT.
SMALL_RESPONSE_SEND_BUFFER = 8192
# Linux raises a smaller send buffer to its minimum, which a few plain answers fill.
SMALLEST_SEND_BUFFER = 1
# Pieces before the failing one in /probe/fail: the shim fails a body piece, one sendmsg() each from
# Zephyr v4.5.0, so 1 lets the first piece (with the headers) through and stops the second.
SENDS_BEFORE_SECOND_BODY_PIECE = 1
# The server's plain 404 is one send. On the offload that send can wait out the send timeout twice: for room,
# then in the host's own send, which has the same timeout.
PLAIN_ANSWER_STALL_BOUND_S = 2 * SEND_TIMEOUT_S + SLACK_S
# The smallest segment size Linux lets a client announce. Linux sizes a new connection's send buffer from the
# segment size, so a client that announces this keeps the server's buffer small enough for plain answers to
# fill it.
SMALL_SEGMENT = 88
# TCP states as Linux numbers them in /proc/net/tcp (include/net/tcp_states.h).
TCP_STATES = {"01": "ESTABLISHED", "02": "SYN_SENT", "03": "SYN_RECV", "04": "FIN_WAIT1", "05": "FIN_WAIT2",
              "06": "TIME_WAIT", "07": "CLOSE", "08": "CLOSE_WAIT", "09": "LAST_ACK", "0A": "LISTEN",
              "0B": "CLOSING"}
# Lines of the image's output printed after a failed case.
IMAGE_LOG_TAIL_LINES = 60

ADMIN = "crux_session=admin"
VIEWER = "crux_session=viewer"
PLAIN_404 = b"HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nNot Found"
PLAIN_405 = b"HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 18\r\n\r\nMethod Not Allowed"
PLAIN_409 = b"HTTP/1.1 409 Conflict\r\n\r\n"
SECURITY_HEADERS = {
    "content-security-policy": "default-src 'self'; frame-ancestors 'none'",
    "x-content-type-options": "nosniff",
    "referrer-policy": "no-referrer",
    "cache-control": "no-store",
}
# 256 bits in base64url, the size of each session token.
TOKEN = "A" * 43
# The value of CRUX_WEB_ERR_FAILED in <crux/web.h>.
CRUX_WEB_ERR_FAILED = -5
BROWSER_COOKIE = f"crux_session=admin{'0' * 38}; XSRF-TOKEN={TOKEN}"

results = {}
# An ssl.SSLContext when a driver runs these cases over TLS, as tests/native/web_https does.
TLS = None


class Closed(Exception):
    """The server closed the connection before a whole response."""


class TlsSocket:
    """An ssl socket whose end of stream reads as a plain socket's, so that each case reads the same.

    The server closes a client without close_notify, which ssl reports as an error.
    """

    def __init__(self, sock):
        self.tls = sock

    def recv(self, size):
        try:
            return self.tls.recv(size)
        except (ssl.SSLZeroReturnError, ssl.SSLEOFError):
            return b""
        except ssl.SSLError as error:
            raise ConnectionResetError(str(error)) from error

    def sendall(self, data):
        try:
            self.tls.sendall(data)
        except ssl.SSLError as error:
            raise ConnectionResetError(str(error)) from error

    def __getattr__(self, name):
        return getattr(self.tls, name)


class Client:
    def __init__(self, rcvbuf=None, timeout=20.0, segment=None):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        if rcvbuf is not None:
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, rcvbuf)
        if segment is not None:
            # Announced in the SYN, so it limits the server's segments to this client.
            self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_MAXSEG, segment)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.sock.settimeout(timeout)
        self.sock.connect((HOST, PORT))
        if TLS is not None:
            # The handshake gets the usual time, whatever a case then sets for its reads.
            self.sock.settimeout(20.0)
            self.sock = TlsSocket(TLS.wrap_socket(self.sock, server_hostname="localhost"))
            self.sock.settimeout(timeout)
        self.buffer = b""

    def close(self):
        self.sock.close()

    def reset(self):
        """Close with a TCP reset rather than a FIN."""
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        self.sock.close()

    def send(self, data):
        self.sock.sendall(data)

    def fill(self):
        data = self.sock.recv(65536)
        if not data:
            raise Closed()
        self.buffer += data

    def read_raw_until_close(self):
        """Everything until the peer closes, however long that is within the timeout."""
        try:
            while True:
                self.fill()
        except (Closed, ConnectionResetError):
            pass
        data, self.buffer = self.buffer, b""
        return data

    def is_closed_within(self, seconds):
        self.sock.settimeout(seconds)
        try:
            while True:
                self.fill()
        except (Closed, ConnectionResetError):
            return True
        except TimeoutError:
            return False
        finally:
            self.sock.settimeout(20.0)

    def read_response(self):
        while b"\r\n\r\n" not in self.buffer:
            self.fill()
        head, self.buffer = self.buffer.split(b"\r\n\r\n", 1)
        lines = head.decode("latin-1").split("\r\n")
        status = int(lines[0].split()[1])
        headers = {}
        multi = {}
        for line in lines[1:]:
            name, value = line.split(":", 1)
            headers[name.lower()] = value.strip()
            multi.setdefault(name.lower(), []).append(value.strip())
        if headers.get("transfer-encoding") == "chunked":
            body = self.read_chunked()
        elif "content-length" in headers:
            body = self.read_exact(int(headers["content-length"]))
        else:
            body = b""
        return Response(status, headers, multi, body)

    def read_exact(self, length):
        while len(self.buffer) < length:
            self.fill()
        data, self.buffer = self.buffer[:length], self.buffer[length:]
        return data

    def read_chunked(self):
        body = b""
        while True:
            while b"\r\n" not in self.buffer:
                self.fill()
            size_line, self.buffer = self.buffer.split(b"\r\n", 1)
            size = int(size_line, 16)
            data = self.read_exact(size + 2)
            if size == 0:
                return body
            body += data[:-2]

    def request(self, method, path, headers=None, body=b""):
        self.send(encode(method, path, headers, body))
        return self.read_response()


class Response:
    def __init__(self, status, headers, multi, body):
        self.status = status
        self.headers = headers
        self.multi = multi
        self.body = body

    def json(self):
        return json.loads(self.body)


def encode(method, path, headers=None, body=b"", version="1.1"):
    lines = [f"{method} {path} HTTP/{version}", f"Host: {HOST}:{PORT}"]
    for name, value in (headers or {}).items():
        lines.append(f"{name}: {value}")
    if body and not any(name.lower() == "content-length" for name in headers or {}):
        lines.append(f"Content-Length: {len(body)}")
    return ("\r\n".join(lines) + "\r\n\r\n").encode("latin-1") + body


def one(method, path, headers=None, body=b""):
    client = Client()
    try:
        return client.request(method, path, headers, body)
    finally:
        client.close()


def raw_exchange(data, timeout=INACTIVITY_S + SLACK_S + 2.0):
    client = Client(timeout=timeout)
    try:
        client.send(data)
        return client.read_raw_until_close()
    finally:
        client.close()


def stats():
    return one("GET", "/probe/stats").json()


def wait_for_settled():
    """Let a closing client's slot return. Every held slot is gone within the inactivity timer."""
    time.sleep(0.2)


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def expect_security_headers(response):
    for name, value in SECURITY_HEADERS.items():
        check(response.headers.get(name) == value, f"{name}: {response.headers.get(name)!r}")
    check("strict-transport-security" not in response.headers, "HSTS must not be sent")
    check("access-control-allow-origin" not in response.headers, "CORS must not be sent")


def expect_error(response, status, code):
    check(response.status == status, f"status {response.status}, wanted {status}")
    check(response.json() == {"code": code}, f"body {response.body!r}")
    expect_security_headers(response)


# Routing.

def case_routes_and_merged_methods():
    check(one("POST", "/api/v1/session", body=b"{}").json()["route"] == "login", "POST reaches login")
    response = one("DELETE", "/api/v1/session", {"Cookie": ADMIN, "X-XSRF-TOKEN": "t"})
    check(response.status == 200 and response.json()["route"] == "logout", "second method merged")
    response = one("GET", "/api/v1/status", {"Cookie": VIEWER})
    check(response.json()["route"] == "status", "fixed route")
    check(response.headers["transfer-encoding"] == "chunked", "the server always sends chunked")
    expect_security_headers(response)


def case_wildcard_not_captured_by_shorter_fixed_route():
    response = one("GET", "/api/v1/session/attempt/abc-1")
    check(response.status == 200, f"status {response.status}: /api/v1/session must not capture it")
    check(response.json() == {"route": "attempt", "id": "abc-1", "query": ""}, f"{response.body!r}")
    check(one("GET", "/api/v1/session/attempt/abc?x=/y").json()["query"] == "x=/y", "query")


def case_deeper_wildcard_first():
    response = one("GET", "/api/v1/files/logs/a.txt", {"Cookie": VIEWER})
    check(response.json()["route"] == "file_item", f"{response.body!r}")
    response = one("GET", "/api/v1/files/logs", {"Cookie": VIEWER})
    check(response.json()["route"] == "file_list", f"{response.body!r}")


def case_deeper_path_is_json_404():
    for path in ("/api/v1/status/x", "/api/v1/status/x/y", "/api/v1/session/attempt/a/b",
                 "/api/v1/session/me/x", "/api/v1/files/a/b/c", "/api/v1/status/"):
        expect_error(one("GET", path, {"Cookie": ADMIN}), 404, "not_found")
    # Before any access check: a deeper path with no session is also 404, not 401.
    expect_error(one("GET", "/api/v1/status/x"), 404, "not_found")


def case_path_forms():
    # The server removes dot segments first, so these reach the real route and its access class.
    check(one("GET", "/api/v1/status/../status").status == 401, "normalised, and access enforced")
    check(one("GET", "/api/v1/session/attempt/../../status").status == 401, "public route escaped")
    response = one("GET", "/api/v1/session/attempt/../../status", {"Cookie": ADMIN})
    check(response.json()["route"] == "status", f"{response.body!r}")
    # Nothing is decoded.
    for path in ("/api/v1/session/attempt/%2e%2e", "/api/v1/session/attempt/a%2Fb",
                 "/api/v1/status%2Fx", "/api/v1/session/attempt/a;b"):
        response = one("GET", path)
        check(response.status in (404, 405), f"{path}: {response.status}")
        check(response.status != 200, path)


def case_project_route():
    check(one("GET", "/api/v1/app/pump").status == 401, "project permission route")
    check(one("GET", "/api/v1/app/pump", {"Cookie": VIEWER}).json() == {"speed": 42}, "project route")
    check(one("GET", "/api/v1/app/pump/7", {"Cookie": VIEWER}).status == 200, "project wildcard route")


# The server's own responses, declared in the design.

def case_server_plain_responses():
    check(raw_exchange(encode("GET", "/nothing", {"Connection": "close"})) == PLAIN_404, "plain 404")
    check(raw_exchange(encode("PUT", "/api/v1/status", {"Connection": "close"})) == PLAIN_405,
          "plain 405")
    check(raw_exchange(encode("HEAD", "/api/v1/status", {"Connection": "close"})) == PLAIN_405,
          "HEAD has no route, and must not reach the server's bare 200")
    check(raw_exchange(encode("OPTIONS", "/api/v1/status", {"Connection": "close"})) == PLAIN_405,
          "OPTIONS")
    # A deeper path under a route without this method, which the server answers from the parent's mask.
    check(raw_exchange(encode("GET", "/api/v1/session/x", {"Connection": "close"})) == PLAIN_405,
          "a deeper path where the parent has no such method")
    holder = Client()
    holder.send(encode("POST", "/api/v1/session", {"Content-Length": "10"}, b"ab"))
    time.sleep(0.2)
    check(raw_exchange(encode("POST", "/api/v1/session", {"Content-Length": "2"}, b"ok")) == PLAIN_409,
          "plain 409, and closed")
    holder.close()
    wait_for_settled()
    results["server_plain"] = {
        "404": PLAIN_404.decode(), "405": PLAIN_405.decode(), "409": PLAIN_409.decode()}


# Enforcement.

def case_enforcement():
    expect_error(one("GET", "/api/v1/status"), 401, "unauthorized")
    expect_error(one("GET", "/api/v1/status", {"Cookie": "crux_session=forged"}), 401, "unauthorized")
    check(one("GET", "/api/v1/network", {"Cookie": VIEWER}).status == 200, "permitted")
    expect_error(one("PUT", "/api/v1/network", {"Cookie": VIEWER, "X-XSRF-TOKEN": "t"}, b"{}"), 403,
                 "permission_denied")
    check(one("PUT", "/api/v1/network", {"Cookie": ADMIN, "X-XSRF-TOKEN": "t"}, b"{}").status == 200,
          "permitted write")
    expect_error(one("PUT", "/api/v1/network", {"Cookie": ADMIN}, b"{}"), 403, "csrf_rejected")


# Header capture.

def echo_lengths(headers, body=b"{}"):
    return one("POST", "/probe/echo", headers, body).json()


def browser_headers():
    return {
        "Cookie": BROWSER_COOKIE,
        "Origin": "https://192.168.100.200:8443",
        "X-XSRF-TOKEN": TOKEN,
        "X-Crux-Request": "1",
        "Content-Type": "application/json",
        "User-Agent": "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) "
                      "Chrome/131.0.0.0 Safari/537.36",
        "Accept": "application/json, text/plain, */*",
        "Accept-Language": "ko-KR,ko;q=0.9,en-US;q=0.8,en;q=0.7",
        "Accept-Encoding": "gzip, deflate, br, zstd",
        "Sec-Fetch-Site": "same-origin",
        "Sec-Fetch-Mode": "cors",
        "Sec-Fetch-Dest": "empty",
        "Referer": "https://192.168.100.200:8443/",
    }


def case_header_capture_browser_shape():
    lengths = echo_lengths(browser_headers())
    check(lengths == {"cookie": len(BROWSER_COOKIE), "origin": 28, "host": len(f"{HOST}:{PORT}"),
                      "xsrf": 43, "request": 1, "type": 16, "length": 1, "body": 2}, f"{lengths}")
    results["capture_browser_shape"] = lengths


def case_header_capture_trickled():
    client = Client(timeout=60.0)
    data = encode("POST", "/probe/echo", browser_headers(), b"{}")
    for offset in range(0, len(data)):
        client.send(data[offset:offset + 1])
    lengths = client.read_response().json()
    client.close()
    check(lengths["cookie"] == len(BROWSER_COOKIE) and lengths["request"] == 1, f"{lengths}")
    results["capture_one_byte_per_send_bytes"] = len(data)


def case_header_capture_limits():
    # A parsed value holds 511 bytes, then the server drops it, and a dropped header is rejected.
    longest = "a=" + "b" * 509
    check(echo_lengths({"Cookie": longest})["cookie"] == 511, "the longest Cookie")
    expect_error(one("GET", "/probe/echo", {"Cookie": longest + "c"}), 400, "bad_request")
    expect_error(one("GET", "/api/v1/status", {"Cookie": ADMIN + "; pad=" + "c" * 600}), 400,
                 "bad_request")
    # The capture buffer overflows too, however the bytes are divided, rather than losing a header.
    client_headers = {"Cookie": longest, "Origin": "o" * 400, "X-XSRF-TOKEN": "x" * 400}
    expect_error(one("GET", "/probe/echo", client_headers), 400, "bad_request")
    # An uncaptured header of any size does not matter.
    check(echo_lengths({"Cookie": ADMIN, "X-Other": "v" * 2000})["cookie"] == len(ADMIN), "other")
    # Repeated: which one would a check read?
    expect_error(one("GET", "/probe/echo", {"Cookie": ADMIN, "cookie": VIEWER}), 400, "bad_request")
    results["capture_cookie_max_bytes"] = 511


# Bodies and form checks.

def case_body_form_checks():
    response = one("POST", "/api/v1/session", {"Content-Length": "513"}, b"x" * 513)
    expect_error(response, 413, "payload_too_large")
    check(response.headers.get("connection") == "close", "closed after an early answer")
    expect_error(one("POST", "/api/v1/session", {"Transfer-Encoding": "chunked"}), 400, "bad_request")
    expect_error(one("GET", "/api/v1/status", {"Cookie": ADMIN, "Content-Length": "4"}, b"abcd"), 400,
                 "bad_request")
    expect_error(one("POST", "/api/v1/session/deeper", {"Content-Length": "4"}), 404, "not_found")
    check(one("POST", "/api/v1/session", {"Content-Length": "512"}, b"x" * 512).json()["body"] == 512,
          "a body spanning reads")


def case_early_answer_and_keep_alive():
    client = Client()
    for _ in range(3):
        check(client.request("GET", "/api/v1/status", {"Cookie": ADMIN}).status == 200, "kept")
        check(client.request("POST", "/api/v1/session", body=b"{}").status == 200, "kept")
        check(client.request("GET", "/api/v1/status/x").status == 404, "kept after a JSON 404")
    client.close()


def case_protocol_edges():
    before = stats()
    # A protocol upgrade: the server sends its own 426 and would go on to run the resource.
    data = raw_exchange(encode("GET", "/api/v1/status", {"Cookie": ADMIN, "Connection": "Upgrade",
                                                         "Upgrade": "websocket"}))
    check(data.startswith(b"HTTP/1.1 426"), f"{data[:40]!r}")
    # HTTP/2 is compiled out, so its preface closes.
    data = raw_exchange(b"PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n")
    check(b"status" not in data, f"{data[:40]!r}")
    # Pipelined in one buffer: the server joins the URLs, so nothing routes, and neither handler runs.
    first = encode("GET", "/api/v1/status", {"Cookie": ADMIN})
    data = raw_exchange(first + first + encode("GET", "/nothing", {"Connection": "close"}))
    check(b'"route"' not in data, f"{data[:120]!r}")
    # The joined URL is what routes, and access applies to it, so a joined path gets no way round it.
    joined = b"GET /api/v1 HTTP/1.1\r\nHost: a\r\n\r\nGET /status HTTP/1.1\r\nConnection: close\r\n"
    data = raw_exchange(joined + b"\r\n")
    check(data.startswith(b"HTTP/1.1 401 "), f"{data[:60]!r}")
    data = raw_exchange(joined + f"Cookie: {ADMIN}\r\n\r\n".encode())
    check(data.startswith(b"HTTP/1.1 200 ") and b'"route":"status"' in data, f"{data[:60]!r}")
    # A header sent in both is a duplicate, however it arrived.
    data = raw_exchange(joined.replace(b"Connection: close", b"Host: b\r\nConnection: close") + b"\r\n")
    check(data.startswith(b"HTTP/1.1 400 "), f"{data[:60]!r}")
    # A URL over the server's limit.
    data = raw_exchange(encode("GET", "/" + "a" * 300))
    check(data.startswith(b"HTTP/1.1 500"), f"{data[:40]!r}")
    # A malformed request line.
    data = raw_exchange(b"GET /api/v1/status HTP/1.1\r\nHost: padding-for-the-preface\r\n\r\n")
    check(data.startswith(b"HTTP/1.1 500") or data == b"", f"{data[:40]!r}")
    after = stats()
    check(after["handlers"] == before["handlers"] + 2, f"stats and the joined path: {before} {after}")
    # HTTP/1.0: no chunks, and the server closes.
    data = raw_exchange(encode("GET", "/api/v1/status", {"Cookie": ADMIN}, version="1.0"))
    check(b'{"route":"status","body":0}' in data, f"{data!r}")
    # The server waits for 24 bytes before it looks at a request, which a browser always sends.
    started = time.monotonic()
    data = raw_exchange(b"GET /x HTTP/1.1\r\n\r\n")
    results["short_request_closed_after_s"] = round(time.monotonic() - started, 2)
    check(data == b"", f"{data!r}")


# Release of a route.

def post_partial(client):
    client.send(encode("POST", "/api/v1/session", {"Content-Length": "100"}, b"ab"))


def wait_route_free(limit):
    """Poll the login route with a complete request until it stops answering 409."""
    started = time.monotonic()
    while time.monotonic() - started < limit:
        try:
            response = one("POST", "/api/v1/session", body=b"{}")
            if response.status == 200:
                return time.monotonic() - started
        except (Closed, ConnectionResetError):
            pass
        time.sleep(0.05)
    raise AssertionError("the route stayed held")


def case_disconnect_releases_route():
    before = stats()
    for leave in (Client.close, Client.reset):
        holder = Client()
        post_partial(holder)
        time.sleep(0.2)
        check(raw_exchange(encode("POST", "/api/v1/session", body=b"{}")) == PLAIN_409, "held")
        leave(holder)
        released = wait_route_free(1.0 + SLACK_S)
        results[f"released_after_{leave.__name__}_s"] = round(released, 3)
    after = stats()
    check(after["aborted"] == before["aborted"] + 2, f"{before} {after}")


def case_partial_body_closed_by_inactivity():
    holder = Client()
    started = time.monotonic()
    post_partial(holder)
    check(holder.is_closed_within(INACTIVITY_S + SLACK_S), "the silent client must be closed")
    held = time.monotonic() - started
    check(INACTIVITY_S - 0.5 <= held <= INACTIVITY_S + SLACK_S, f"held {held}")
    holder.close()
    wait_route_free(1.0)
    results["partial_body_silent_held_s"] = round(held, 2)


def case_trickled_body_closed_by_deadline():
    """The inactivity timer restarts on every byte. Only the whole-request deadline stops this."""
    before = stats()
    holder = Client()
    started = time.monotonic()
    holder.send(encode("POST", "/api/v1/session", {"Content-Length": "500"}))
    closed_at = None
    data = b""
    for _ in range(int((DEADLINE_S + SLACK_S + INACTIVITY_S) / 0.2)):
        try:
            holder.send(b"x")
        except (BrokenPipeError, ConnectionResetError):
            closed_at = time.monotonic() - started
            break
        holder.sock.settimeout(0.2)
        try:
            chunk = holder.sock.recv(4096)
            if not chunk:
                closed_at = time.monotonic() - started
                break
            data += chunk
        except TimeoutError:
            pass
    holder.close()
    check(closed_at is not None, "the deadline must close a trickling client")
    check(DEADLINE_S - 0.3 <= closed_at <= DEADLINE_S + SLACK_S, f"closed at {closed_at}")
    check(data == b"", f"the close sends nothing, and no plain 500: {data[:60]!r}")
    wait_route_free(1.0)
    after = stats()
    check(after["deadlines"] == before["deadlines"] + 1, f"{before} {after}")
    results["trickled_body_closed_s"] = round(closed_at, 2)


def case_slow_head_then_slow_body_to_a_route_is_served():
    """A head and a body that each end in time, and together last longer than the header deadline. That deadline ends
    with the head of a request that a route takes, and the request deadline starts there."""
    data = encode("POST", "/probe/echo", {"Content-Length": "4"}, b"abcd")
    head, body = data[:-4], data[-4:]
    client = Client()
    started = time.monotonic()
    try:
        client.send(head[:30])
        time.sleep(0.65 * HEADER_DEADLINE_S)
        client.send(head[30:])
        for index in range(len(body)):
            time.sleep(0.65 * DEADLINE_S / len(body))
            client.send(body[index:index + 1])
        lasted = time.monotonic() - started
        response = client.read_response()
    finally:
        client.close()
    check(response.status == 200, f"status {response.status}")
    check(lasted > HEADER_DEADLINE_S, f"{lasted:.2f} s does not pass the header deadline, so this shows nothing")
    results["slow_head_then_slow_body_s"] = round(lasted, 2)


def case_deadline_then_silent_closes_before_inactivity():
    """The check runs on a chunk, and its error must close, which -EAGAIN would not."""
    holder = Client()
    holder.send(encode("POST", "/api/v1/session", {"Content-Length": "500"}, b"a"))
    time.sleep(DEADLINE_S + 0.2)
    holder.send(b"b")
    started = time.monotonic()
    closed = holder.is_closed_within(INACTIVITY_S - 1.0)
    waited = time.monotonic() - started
    data = holder.buffer
    holder.close()
    check(closed, f"not closed within {waited} s, before the inactivity timer")
    check(data == b"", f"the close sends nothing: {data[:60]!r}")
    wait_route_free(1.0)
    results["deadline_close_after_last_byte_s"] = round(waited, 3)


# Slots.

def peer_closed(client):
    """Whether the server has closed the connection, looking for a moment only."""
    try:
        return client.is_closed_within(0.05)
    except OSError:
        return True


def three_tricklers_closed_by_header_deadline(first, piece):
    """Three clients take every slot: each sends `first`, then `piece` every third of the inactivity
    timeout, reading whatever arrives, while a fourth client waits for /probe/stats. Each client must be
    closed by the header-phase deadline from its first byte, and the fourth served within that bound.

    Returns the measurements and what each of the three received.
    """
    interval = INACTIVITY_S / 3.0
    holders = [Client() for _ in range(3)]
    started = time.monotonic()
    for holder in holders:
        holder.send(first)
    waiting = {}

    def fourth_client():
        client = Client(timeout=4 * INACTIVITY_S)
        begun = time.monotonic()
        client.send(encode("GET", "/probe/stats"))
        waiting["status"] = client.read_response().status
        waiting["served_after_s"] = time.monotonic() - begun
        client.close()

    time.sleep(0.3)
    thread = threading.Thread(target=fourth_client)
    thread.start()
    closed_at = [None] * len(holders)
    sent = [0] * len(holders)
    while None in closed_at and time.monotonic() - started < 4 * INACTIVITY_S:
        time.sleep(interval)
        for index, holder in enumerate(holders):
            if closed_at[index] is not None:
                continue
            if peer_closed(holder):
                closed_at[index] = time.monotonic() - started
                continue
            try:
                holder.send(piece)
                sent[index] += 1
            except OSError:
                closed_at[index] = time.monotonic() - started
    for holder in holders:
        holder.close()
    thread.join(4 * INACTIVITY_S)
    check(None not in closed_at, f"trickling clients still open after {4 * INACTIVITY_S} s: {closed_at}")
    for when in closed_at:
        check(HEADER_DEADLINE_S - 0.5 <= when <= HEADER_DEADLINE_S + SLACK_S + interval,
              f"closed at {when:.2f} s, the header deadline is {HEADER_DEADLINE_S} s")
    check(min(sent) >= 1, f"each client sent bytes after its first, which restart the timer: {sent}")
    check(not thread.is_alive() and waiting.get("status") == 200, f"the fourth client: {waiting}")
    check(waiting["served_after_s"] <= HEADER_DEADLINE_S + SLACK_S + interval,
          f"the fourth client waited {waiting['served_after_s']:.2f} s")
    measured = {
        "clients": len(holders),
        "header_deadline_s": HEADER_DEADLINE_S,
        "inactivity_s": INACTIVITY_S,
        "closed_after_s": [round(when, 2) for when in closed_at],
        "bytes_after_first_send": sent,
        "fourth_client_served_after_s": round(waiting["served_after_s"], 2),
    }
    return measured, [holder.buffer for holder in holders]


def case_trickled_headers_closed_by_deadline():
    """Received bytes restart the inactivity timer but not the header-phase deadline."""
    prefix = b"GET /api/v1/status HTTP/1.1\r\nHost: padding-so-the-preface-passes\r\nX-Slow: "
    results["trickled_headers"], _ = three_tricklers_closed_by_header_deadline(prefix, b"a")


def trickled_body_after_plain_answer(method, path, answer):
    """A body to a request the server has already answered itself.

    No route callback runs, so the request deadline does not apply, and every body byte restarts the
    inactivity timer. The header-phase deadline, kept running from the first byte, must bound it.
    """
    head = encode(method, path, {"Content-Length": "100000"})
    measured, received = three_tricklers_closed_by_header_deadline(head, b"x")
    for data in received:
        check(data.startswith(answer), f"the server's own answer came first: {data[:60]!r}")
    return measured


def case_trickled_body_after_plain_404_closed_by_deadline():
    results["trickled_body_after_plain_404"] = trickled_body_after_plain_answer("POST", "/nothing",
                                                                                PLAIN_404)


def case_trickled_body_after_plain_405_closed_by_deadline():
    # /api/v1/status takes GET only, so the server answers PUT before any callback.
    results["trickled_body_after_plain_405"] = trickled_body_after_plain_answer("PUT", "/api/v1/status",
                                                                                PLAIN_405)


def case_body_to_wrong_path_within_deadline_kept():
    """A body to a path with no resource that ends within the deadline keeps the connection, and the
    next request after an idle gap longer than the deadline is served."""
    client = Client()
    try:
        client.send(encode("POST", "/nothing", {"Content-Length": "4"}, b"ab"))
        response = client.read_response()
        check(response.status == 404 and response.body == b"Not Found", f"status {response.status}")
        time.sleep(HEADER_DEADLINE_S / 4.0)
        client.send(b"cd")
        # Idle past the header deadline, within the inactivity timer.
        time.sleep(HEADER_DEADLINE_S + 0.3)
        client.send(encode("GET", "/probe/stats"))
        # Zephyr v4.5.0 answers each later piece of that body with another plain 404.
        for _ in range(3):
            response = client.read_response()
            if response.status != 404:
                break
        check(response.status == 200, f"the next request on the kept connection: {response.status}")
    finally:
        client.close()
    results["body_to_wrong_path_kept_connection"] = {"body_spread_s": HEADER_DEADLINE_S / 4.0,
                                                     "idle_between_s": HEADER_DEADLINE_S + 0.3}


def case_split_headers_within_deadline_are_served():
    """An ordinary slow client: a head in pieces that ends within the deadline is served, and the
    deadline starts again with each request on a kept connection, after an idle gap longer than it."""
    client = Client()
    try:
        for _ in range(2):
            data = encode("GET", "/probe/stats")
            pieces = (data[:20], data[20:40], data[40:])
            for index, piece in enumerate(pieces):
                if index:
                    time.sleep(HEADER_DEADLINE_S / 3.0)
                client.send(piece)
            check(client.read_response().status == 200, "a head that ends within the deadline")
            # Idle past the header deadline, within the inactivity timer.
            time.sleep(HEADER_DEADLINE_S + 0.3)
    finally:
        client.close()
    results["split_headers_kept_connection"] = {"requests": 2,
                                                "head_spread_s": round(2 * HEADER_DEADLINE_S / 3.0, 2),
                                                "idle_between_s": HEADER_DEADLINE_S + 0.3}


def case_second_start_is_refused_and_changes_nothing():
    """A second crux_web_start() while a request is open, from another thread than the server's."""
    before = stats()
    client = Client()
    try:
        response = client.request("GET", "/probe/second-start")
    finally:
        client.close()
    check(response.status == 200, f"the open request completes: {response.status}")
    check(response.json() == {"second_start": CRUX_WEB_ERR_FAILED}, f"body {response.body!r}")
    after = stats()
    # The stats request counts itself, so an untouched core shows two more: the open one and this.
    check(after["requests"] == before["requests"] + 2, f"the core was reset: {before} {after}")
    results["second_start"] = {"result": response.json()["second_start"],
                               "requests_before": before["requests"],
                               "requests_after": after["requests"]}


def case_client_slots():
    idle = [Client() for _ in range(3)]
    for client in idle:
        check(client.request("GET", "/api/v1/status", {"Cookie": ADMIN}).status == 200, "served")
    started = time.monotonic()
    fourth = Client()
    fourth.send(encode("GET", "/api/v1/status", {"Cookie": ADMIN}))
    check(fourth.read_response().status == 200, "the fourth is served once a slot ends")
    waited = time.monotonic() - started
    fourth.close()
    check(waited >= INACTIVITY_S - 1.0, f"three idle keep-alive connections took all slots: {waited}")
    for client in idle:
        client.close()
    wait_for_settled()
    results["client_slots"] = {"max_clients": 3, "fourth_waited_s": round(waited, 2),
                               "note": "idle keep-alive connections hold a slot until the timer"}


# Stalls of the single server thread.

class Pinger:
    """Small requests on one connection, with a ping that never finishes counted at its full wait."""

    def __init__(self, timeout=30.0):
        self.stop = threading.Event()
        self.latencies = []
        self.unfinished = 0
        self.closed_by_server = 0
        self.longest_gap = 0.0
        self.started = None
        self.timeout = timeout
        self.thread = threading.Thread(target=self.run)

    def run(self):
        client = Client(timeout=self.timeout)
        last_done = time.monotonic()
        try:
            while not self.stop.is_set():
                self.started = time.monotonic()
                try:
                    client.send(encode("GET", "/api/v1/status", {"Cookie": ADMIN}))
                    client.read_response()
                except TimeoutError:
                    self.unfinished += 1
                    self.latencies.append(time.monotonic() - self.started)
                    client.close()
                    client = Client(timeout=self.timeout)
                    continue
                except (OSError, Closed):
                    # A stall longer than the inactivity timer closes other clients' connections.
                    self.closed_by_server += 1
                    client.close()
                    client = Client(timeout=self.timeout)
                    continue
                now = time.monotonic()
                self.latencies.append(now - self.started)
                self.longest_gap = max(self.longest_gap, now - last_done)
                last_done = now
                self.started = None
                time.sleep(0.01)
        finally:
            client.close()

    def waiting_s(self):
        started = self.started
        return 0.0 if started is None else time.monotonic() - started

    def __enter__(self):
        self.thread.start()
        time.sleep(0.2)
        return self

    def __exit__(self, *_):
        self.stop.set()
        self.thread.join()

    def summary(self):
        ordered = sorted(self.latencies)
        return {
            "samples": len(ordered),
            "unfinished": self.unfinished,
            "closed_by_server": self.closed_by_server,
            "median_ms": round(ordered[len(ordered) // 2] * 1000, 1),
            "max_ms": round(max(ordered[-1], self.longest_gap) * 1000, 1),
        }


def case_baseline_latency():
    with Pinger() as pinger:
        time.sleep(1.5)
    results["baseline_latency"] = pinger.summary()


def case_slow_handler_stalls_others():
    before = stats()
    with Pinger() as pinger:
        check(one("GET", "/probe/slow/500").status == 200, "slow handler")
        time.sleep(0.1)
    summary = pinger.summary()
    check(summary["max_ms"] >= 450, f"a handler stalls every client: {summary}")
    after = stats()
    check(after["overruns"] == before["overruns"] + 1, f"{before} {after}")
    results["handler_500ms_stall"] = {**summary, "handler_max_ms": after["handler_max_ms"]}


def case_large_static_body_in_pieces():
    client = Client()
    response = client.request("GET", "/probe/static/20000")
    check(len(response.body) == 20000, f"{len(response.body)}")
    check(response.body[:4] == b"abcd" and response.body[26:28] == b"ab", "content")
    check(client.request("GET", "/probe/static/0").status == 200, "empty, and the connection is kept")
    client.close()


def case_slow_reader_no_progress():
    """A reader that reads nothing: each send waits for its timeout, then the server gives up."""
    reader = Client(rcvbuf=4096)
    with Pinger() as pinger:
        reader.send(encode("GET", "/probe/static/8000000"))
        time.sleep(SEND_TIMEOUT_S * 3 + 0.5)
    summary = pinger.summary()
    reader.reset()
    wait_for_settled()
    check(summary["unfinished"] == 0, f"a ping never finished: {summary}")
    check(summary["max_ms"] <= STALL_BOUND_S * 1000, f"{summary}")
    results["slow_reader_no_progress"] = {**summary, "send_timeout_ms": int(SEND_TIMEOUT_S * 1000)}


def case_slow_reader_held_slot_closes():
    """A reader that stops, then drains. Which close comes first varies, so this records which."""
    before = stats()["response_deadlines"]
    reader = Client(rcvbuf=4096)
    reader.send(encode("GET", "/probe/static/8000000"))
    started = time.monotonic()
    time.sleep(SEND_TIMEOUT_S + 0.2)
    closed = reader.is_closed_within(INACTIVITY_S + RESPONSE_DEADLINE_S + SLACK_S + 4.0)
    # The receive above drains what is queued, so the send may progress before it stops.
    reader.reset()
    check(closed, "a stalled reader must lose its slot")
    released = round(time.monotonic() - started, 2)
    wait_for_settled()
    results["slow_reader_drains_later"] = {
        "released_s": released,
        "by_response_deadline": stats()["response_deadlines"] == before + 1,
    }


def case_slow_reader_with_progress():
    """A reader that drains a little before each send times out. The response deadline bounds it."""
    before = stats()
    reader = Client(rcvbuf=4096, timeout=0.05)
    reader.send(encode("GET", "/probe/static/8000000"))
    started = time.monotonic()
    total = 0
    with Pinger() as pinger:
        while time.monotonic() - started < RESPONSE_DEADLINE_S + SEND_TIMEOUT_S * 2 + SLACK_S:
            try:
                data = reader.sock.recv(2048)
                if not data:
                    break
                total += len(data)
            except TimeoutError:
                pass
            except ConnectionResetError:
                break
            time.sleep(0.1)
    summary = pinger.summary()
    reader.reset()
    wait_for_settled()
    after = stats()
    # The client sees the close only after draining what the host still holds for it.
    check(after["response_deadlines"] == before["response_deadlines"] + 1, f"{before} {after}")
    check(total < 8000000, "the response must be cut")
    check(summary["unfinished"] == 0, f"a ping never finished: {summary}")
    check(summary["max_ms"] <= STALL_BOUND_S * 1000, f"{summary}")
    results["slow_reader_with_progress"] = {
        **summary, "bytes_read": total, "response_deadline_ms": int(RESPONSE_DEADLINE_S * 1000)}


def fill_a_silent_readers_socket():
    """Small requests to a reader that reads nothing, until a stall shows. Returns the other client's view."""
    reader = Client(rcvbuf=2048)
    check(reader.request("GET", f"/probe/send-buffer/{SMALL_RESPONSE_SEND_BUFFER}").status == 200, "arming")
    request = encode("GET", "/api/v1/status", {"Cookie": ADMIN})
    sent = 0
    with Pinger() as pinger:
        limit = time.monotonic() + 40.0
        while time.monotonic() < limit:
            # Paced, because requests that the server reads together have their URLs joined.
            if pinger.waiting_s() > 0.2:
                time.sleep(0.05)
                continue
            if pinger.latencies and max(pinger.latencies) >= SENDS_OF_A_SMALL_RESPONSE * SEND_TIMEOUT_S:
                break
            try:
                reader.send(request)
            except OSError:
                break
            sent += 1
            time.sleep(0.03)
        time.sleep(0.2)
    reader.reset()
    wait_for_settled()
    return {**pinger.summary(), "requests_to_fill": sent}


def case_slow_reader_small_responses():
    """A silent reader whose socket is full: a one-piece response never meets the response deadline.

    How far it goes depends on the socket's state when the buffer fills. With no room at all a send fails
    and the server closes that client on its next request, so this tries a few times for the worst case.
    """
    attempts = []
    for _ in range(4):
        attempts.append(fill_a_silent_readers_socket())
        if attempts[-1]["max_ms"] >= SENDS_OF_A_SMALL_RESPONSE * SEND_TIMEOUT_S * 1000:
            break
    summary = max(attempts, key=lambda attempt: attempt["max_ms"])
    check(all(attempt["unfinished"] == 0 for attempt in attempts), f"a ping never finished: {attempts}")
    check(summary["max_ms"] >= SENDS_OF_A_SMALL_RESPONSE * SEND_TIMEOUT_S * 1000, f"several sends waited: {attempts}")
    check(summary["max_ms"] <= STALL_BOUND_S * 1000, f"{summary}")
    results["slow_reader_small_responses"] = {
        **summary, "attempts": len(attempts), "send_timeout_ms": int(SEND_TIMEOUT_S * 1000),
        "sends_waited": round(summary["max_ms"] / (SEND_TIMEOUT_S * 1000), 1)}


def tcp_queues(local_port, remote_port, tables=("/proc/net/tcp", "/proc/net/tcp6")):
    """State and queued bytes of one loopback TCP socket, from Linux's /proc/net/tcp tables.

    tx_queue is what the socket has sent but not had acknowledged, or not sent yet; rx_queue is what it has
    received and its owner has not read. None where the host has no such table, as on macOS.
    """
    found = False
    for table in tables:
        path = pathlib.Path(table)
        if not path.exists():
            continue
        found = True
        for line in path.read_text(encoding="ascii").splitlines()[1:]:
            fields = line.split()
            local = int(fields[1].rsplit(":", 1)[1], 16)
            remote = int(fields[2].rsplit(":", 1)[1], 16)
            if (local, remote) == (local_port, remote_port):
                tx_queue, rx_queue = (int(value, 16) for value in fields[4].split(":"))
                return {"state": TCP_STATES.get(fields[3], fields[3]), "tx_queue": tx_queue, "rx_queue": rx_queue}
    return {"state": "absent"} if found else None


def reader_connection(reader_port):
    """Both ends of a client's connection: the client's socket, and the server's host socket for it."""
    return {"reader": tcp_queues(reader_port, PORT), "server": tcp_queues(PORT, reader_port)}


def tls_counters():
    """The TLS image's send counters, or None over plain HTTP, whose image has no such route."""
    if TLS is None:
        return None
    counters = one("GET", "/probe/tls/stats").json()
    return {name: counters[name] for name in ("outer_sends", "inner_sends", "real_eagain")}


def case_silent_reader_of_plain_answers_does_not_stall_others():
    """A client that asks only for a path with no resource and never reads.

    The server sends its plain 404 itself, before any route callback, so the adapter's request code never
    sees this client. Once the answers fill the client's window and the server's send buffer, each answer's
    send waits. Another client must still be served within one plain answer's bound.

    The diagnostics (the reader's send timeouts, its last send, both ends' queues and, over TLS, the server's
    send counters) only describe the run: no check reads them. They are there to explain a run in which the
    answers never fill the socket.
    """
    counters_before = tls_counters()
    wait_for_settled()
    # Linux doubles SO_RCVBUF into the receive memory limit. At 2048 (limit 4096), a full window of small
    # segments, once Linux collapses it into one buffer, takes 4352 bytes. The TCP counters
    # suggest that Linux then drops a segment inside the window, so the connection can stall before the answers
    # fill the socket. No packet trace was taken, and passing runs also exceeded the memory limit
    # without dropping. 4096 (limit 8192) leaves room, and the window still closes because the reader
    # reads nothing.
    reader = Client(rcvbuf=4096, timeout=1.0, segment=SMALL_SEGMENT)
    reader_port = reader.sock.getsockname()[1]
    request = encode("GET", "/x")
    sent = 0
    filled_at = None
    stalled = False
    reader_closed = False
    send_timeouts = 0
    first_timeout_s = None
    last_sent_s = None
    reader_error = None
    snapshots = []
    started = time.monotonic()
    next_snapshot = started + 5.0
    with Pinger(timeout=4 * PLAIN_ANSWER_STALL_BOUND_S) as pinger:
        limit = time.monotonic() + 30.0
        while time.monotonic() < limit:
            if time.monotonic() >= next_snapshot:
                snapshots.append({"t_s": round(time.monotonic() - started, 1), **reader_connection(reader_port)})
                next_snapshot += 5.0
            if pinger.waiting_s() > PLAIN_ANSWER_STALL_BOUND_S:
                stalled = True
                break
            if filled_at is None and pinger.latencies and max(pinger.latencies) >= 0.8 * SEND_TIMEOUT_S:
                filled_at = time.monotonic()
                snapshots.append({"t_s": round(filled_at - started, 1), "filled": True,
                                  **reader_connection(reader_port)})
            if filled_at is not None and time.monotonic() - filled_at > 3 * PLAIN_ANSWER_STALL_BOUND_S:
                break
            if reader_closed:
                time.sleep(0.05)
                continue
            try:
                reader.send(request)
                sent += 1
                last_sent_s = time.monotonic() - started
            except TimeoutError:
                # The server has stopped reading this client too. Keep watching the other one.
                send_timeouts += 1
                if first_timeout_s is None:
                    first_timeout_s = time.monotonic() - started
            except OSError as error:
                reader_closed = True
                reader_error = f"{type(error).__name__}: {error}"
            # One request a read, as far as pacing can make it: requests read together share one answer.
            time.sleep(0.005)
        snapshots.append({"t_s": round(time.monotonic() - started, 1), "end": True,
                          **reader_connection(reader_port)})
        # Free the server thread whatever happened, so that the other client's wait ends and is counted.
        reader.reset()
        time.sleep(0.5)
    summary = pinger.summary()
    wait_for_settled()
    counters_after = tls_counters()
    measured = {**summary, "requests_sent": sent, "reader_closed_by_server": reader_closed,
                "segment": SMALL_SEGMENT, "send_timeout_ms": int(SEND_TIMEOUT_S * 1000),
                "bound_ms": int(PLAIN_ANSWER_STALL_BOUND_S * 1000)}
    measured["diagnostics"] = {
        "reader_send_timeouts": send_timeouts,
        "first_timeout_s": None if first_timeout_s is None else round(first_timeout_s, 2),
        "last_sent_s": None if last_sent_s is None else round(last_sent_s, 2),
        "filled_s": None if filled_at is None else round(filled_at - started, 2),
        "reader_error": reader_error,
        "connection": snapshots,
        "tls_send_counters": None if counters_before is None else
        {name: counters_after[name] - counters_before[name] for name in counters_before},
    }
    results["silent_reader_of_plain_answers"] = measured
    check(not stalled and summary["unfinished"] == 0, f"the server thread stalled: {measured}")
    check(summary["max_ms"] <= PLAIN_ANSWER_STALL_BOUND_S * 1000, f"another client waited: {measured}")
    check(filled_at is not None, f"the answers never filled the socket, so this shows nothing: {measured}")


def send_and_time_out(client, data):
    """Send `data`, which the server answers itself, and wait until the send of that answer has timed out.

    The statistics come from the server's only thread, so when this returns, the server has read the data on this
    connection and has finished with it. If it closes a client for such an answer, it has closed this one.
    """
    before = stats()["real_eagain"]
    client.send(data)
    limit = time.monotonic() + PLAIN_ANSWER_STALL_BOUND_S
    while stats()["real_eagain"] == before:
        check(time.monotonic() < limit, f"no answer timed out after {data[:20]!r}")


def server_has_closed(port):
    """Whether the server has closed its socket for the client on `port`, seen in two reads of Linux's tables."""
    for _ in range(2):
        queues = tcp_queues(PORT, port)
        check(queues is not None, "this case needs /proc/net/tcp")
        if queues["state"] == "ESTABLISHED":
            return False
        time.sleep(0.01)
    return True


def reader_whose_answer_timed_out(request=None):
    """A client that never reads, and whose first lost answer is the plain 404 to `request`, or to a GET.

    It returns when the server has finished with that answer, with the number of requests sent. A GET before
    `request` must not be the one whose answer times out. How many answers fit is known only from a connection on
    which one did, so with a `request` this fills one connection to count them and then another.
    """
    fitting = None
    for _ in range(6):
        reader = Client(rcvbuf=4096, timeout=5.0, segment=SMALL_SEGMENT)
        try:
            # A route sets the server's send buffer, so that few answers fill it whatever the host's defaults are.
            check(reader.request("GET", f"/probe/send-buffer/{SMALLEST_SEND_BUFFER}").status == 200, "arming")
            before = stats()["real_eagain"]
            sent = 0
            limit = time.monotonic() + 45.0
            # One request at a time: the statistics come back only after the server has handled it. Near the end each
            # answer waits a send timeout before the offload finds room for it, so this takes about 15 s.
            while stats()["real_eagain"] == before and sent != fitting:
                check(time.monotonic() < limit, f"no answer timed out, so this shows nothing: {sent} requests")
                reader.send(encode("GET", "/x"))
                sent += 1
                time.sleep(0.005)
            if stats()["real_eagain"] != before:
                if request is None:
                    return reader, sent
                fitting = sent - 1
            else:
                reader.send(request)
                if stats()["real_eagain"] != before:
                    return reader, sent + 1
                fitting += 1
        except BaseException:
            reader.reset()
            raise
        reader.reset()
        wait_for_settled()
    raise AssertionError(f"the answer to {request[:20]!r} was never the first to time out")


def closed_after_a_timed_out_plain_answer(request, piece):
    """A client whose plain 404 to `request`, or to a GET, timed out, and which then trickles `piece`. It never reads.

    No route callback runs for anything sent after the 404, so only the header-phase deadline bounds the client's
    slot. The close is read from the server's own socket, so neither a failed nor a slow send of this client
    counts as one. Returns the measurements.
    """
    interval = INACTIVITY_S / 3.0
    reader, requests = reader_whose_answer_timed_out(request)
    port = reader.sock.getsockname()[1]
    try:
        # The deadline of this connection runs from here.
        started = time.monotonic()
        # The server must read this and try to answer it, and must then leave the client open. The next piece goes
        # out only after the deadline, so no other answer can end near the close and be taken for its cause.
        send_and_time_out(reader, piece)
        check(not server_has_closed(port), "closed with the timed-out answer, not at the deadline")
        open_until = time.monotonic() - started
        pieces = 0
        next_piece = started + HEADER_DEADLINE_S + 0.25
        closed_after = None
        while closed_after is None and time.monotonic() - started < 4 * INACTIVITY_S:
            if server_has_closed(port):
                closed_after = time.monotonic() - started
            elif time.monotonic() >= next_piece:
                try:
                    reader.send(piece)
                    pieces += 1
                except ConnectionError:
                    # Closed since the last look, which the next one shows.
                    pass
                next_piece = time.monotonic() + interval
            else:
                time.sleep(0.02)
    finally:
        reader.reset()
        wait_for_settled()
    check(closed_after is not None, f"still open {4 * INACTIVITY_S} s and {pieces} pieces after the timed-out answer")
    # The image's clock stands still while the host's send blocks, so the deadline starts on a clock that is up to
    # one send timeout behind and then catches up. The close comes that much earlier on this clock.
    earliest = HEADER_DEADLINE_S - SEND_TIMEOUT_S - 0.5
    latest = HEADER_DEADLINE_S + PLAIN_ANSWER_STALL_BOUND_S
    check(earliest <= closed_after <= latest, f"closed after {closed_after:.2f} s, not in {earliest} to {latest} s")
    return {"requests_to_fill": requests, "pieces_sent": pieces, "open_after_last_answer_s": round(open_until, 2),
            "closed_after_s": round(closed_after, 2), "header_deadline_s": HEADER_DEADLINE_S}


def case_trickled_body_after_timed_out_plain_404_closed_by_deadline():
    """The server's own 404 to a request times out, and the body of that request never ends."""
    results["trickled_body_after_timed_out_plain_404"] = closed_after_a_timed_out_plain_answer(
        encode("POST", "/nothing", {"Content-Length": "100000"}, b"x"), b"x")


def case_trickled_line_ends_after_timed_out_plain_404_closed_by_deadline():
    """The request is complete. The parser skips line ends before the next one, so no new request starts."""
    results["trickled_line_ends_after_timed_out_plain_404"] = closed_after_a_timed_out_plain_answer(None, b"\r\n")


# How the server closes a client whose time is up.

def server_state(port):
    """The server's side of the connection of the client on `port`, or "absent" when the host keeps nothing of it."""
    queues = tcp_queues(PORT, port)
    check(queues is not None, "this case needs /proc/net/tcp")
    return queues["state"]


def state_after_timed_close(port, started, limit):
    """Wait until the server has closed the client on `port`, which sends nothing and keeps its own socket open.

    Returns the state of the server's side 0.3 s later, and when the close came, counted from `started`.
    """
    while server_state(port) == "ESTABLISHED":
        check(time.monotonic() - started < limit, f"still open after {limit} s")
        time.sleep(0.02)
    closed_after = time.monotonic() - started
    time.sleep(0.3)
    return server_state(port), closed_after


def expect_released_by_timed_close(name, data, answers, period):
    """The server closes this client after `period`. It keeps nothing of the connection, although the client
    does not close its own socket."""
    client = Client()
    port = client.sock.getsockname()[1]
    try:
        if data:
            client.send(data)
        for _ in range(answers):
            check(client.read_response().status == 200, "the request before the wait")
        state, closed_after = state_after_timed_close(port, time.monotonic(), period + SLACK_S)
    finally:
        client.close()
        wait_for_settled()
    check(period - 0.5 <= closed_after, f"closed after {closed_after:.2f} s, before the period of {period} s ended")
    check(state == "absent", f"the server's side of the closed connection is still in {state}")
    results[name] = round(closed_after, 2)


def case_silent_client_is_released_by_inactivity():
    expect_released_by_timed_close("silent_client_released_s", b"", 0, INACTIVITY_S)


def case_idle_client_is_released_by_inactivity():
    """The client has its whole answer and sends no other request."""
    expect_released_by_timed_close("idle_client_released_s", encode("GET", "/probe/stats"), 1, INACTIVITY_S)


def case_unfinished_head_is_released_by_header_deadline():
    expect_released_by_timed_close("unfinished_head_released_s", b"GET /probe/stats HTTP/1.1\r\nHost: x\r\n", 0,
                                   HEADER_DEADLINE_S)


def case_answer_just_before_header_deadline_is_delivered():
    """The server answers this request itself shortly before the header deadline, and the body never ends. The answer
    can still be on its way when the deadline closes the client, so that close is an ordinary one."""
    data = encode("POST", "/nothing", {"Content-Length": "100"}, b"x")
    client = Client()
    port = client.sock.getsockname()[1]
    try:
        started = time.monotonic()
        client.send(data[:30])
        time.sleep(0.75 * HEADER_DEADLINE_S)
        client.send(data[30:])
        # Nothing is read before the close, so the answer has to come through it.
        state, closed_after = state_after_timed_close(port, started, HEADER_DEADLINE_S + SLACK_S)
        received = client.read_raw_until_close()
    finally:
        client.close()
        wait_for_settled()
    check(received == PLAIN_404, f"the answer: {received[:80]!r}")
    check(state in ("FIN_WAIT1", "FIN_WAIT2"), f"not an ordinary close: {state}")
    results["answer_before_header_deadline_closed_s"] = round(closed_after, 2)


# The next request on a connection on which the server's own answer to the last one was lost.

# It carries no cookie and no Host, so that neither a cookie kept from the last request nor the refusal of a second
# Host can hide behind the answer.
NEXT_REQUEST = b"GET /api/v1/status HTTP/1.1\r\nAccept: */*\r\n\r\n"


def expect_closed_without_an_answer(client, data, handlers, held=b""):
    """`data` starts another request. No byte may answer it, and no handler may run for it.

    `held` is the lost answer where a TLS session may still hold it: the close can then send it, and nothing else.
    """
    client.send(data)
    closed = client.is_closed_within(1.0)
    check(client.buffer in (b"", held), f"the next request got an answer: {client.buffer[:80]!r}")
    check(closed, "the connection must be closed, and not left to the header deadline")
    after = stats()["handlers"]
    check(after == handlers + 1, f"a handler ran for the next request: {handlers} {after}")


def case_request_after_timed_out_plain_404_closes():
    """The report of issue #834: the send of a 404 really times out, and the client then reads and goes on."""
    reader, requests = reader_whose_answer_timed_out()
    try:
        answers = PLAIN_404 * (requests - 1)
        check(reader.read_exact(len(answers)) == answers and reader.buffer == b"", "every answer but the last")
        expect_closed_without_an_answer(reader, encode("GET", "/api/v1/status", {"Cookie": ADMIN}),
                                        stats()["handlers"], b"" if TLS is None else PLAIN_404)
    finally:
        reader.close()
    check(one("GET", "/api/v1/status", {"Cookie": ADMIN}).status == 200, "a new connection is served")


def lose_plain_answer(client, request):
    """The server's own answer to `request` fails with -EAGAIN before a byte of it goes out."""
    before = stats()["send_eagain"]
    other = Client()
    # Two sends fail: this client's own answer, and then the one to `request`.
    other.send(encode("GET", "/probe/fail-sends/2"))
    time.sleep(0.2)
    other.close()
    client.send(request)
    time.sleep(0.2)
    counters = stats()
    check(counters["send_eagain"] == before + 2, "the server's own answer must have been lost")
    return counters["handlers"]


def case_request_after_lost_plain_answer_closes():
    """While a send waits for its timeout, the rest of the body and the next request can both arrive, and the server
    then reads them together. The next request can also start in the read of the request whose answer is lost."""
    cookie = {"Cookie": ADMIN}
    length = {**cookie, "Content-Length": "2"}
    chunked = {**cookie, "Transfer-Encoding": "chunked"}
    bare = NEXT_REQUEST
    failures = []
    # The pieces between the lost request and the last one are read alone, and start no request.
    for name, lost, *between, last in (
            ("404", encode("GET", "/x", cookie), bare),
            ("404, then line ends", encode("GET", "/x", cookie), b"\r\n" + bare),
            ("404, in one read with the next method", encode("GET", "/x", cookie) + bare[:4], bare[4:]),
            ("404, in one read with the next first byte", encode("GET", "/x", cookie) + bare[:1], bare[1:]),
            ("404 to a whole body", encode("POST", "/x", cookie, b"{}"), bare),
            ("404 to a whole body, in one read with the next method", encode("POST", "/x", cookie, b"{}") + bare[:4],
             bare[4:]),
            ("404 to a head, then its body", encode("POST", "/x", length), b"{}" + bare),
            ("404 to a head, then its chunks", encode("POST", "/x", chunked), b"2\r\n{}\r\n0\r\n\r\n" + bare),
            ("404 to a head, then its trailer section in two reads", encode("POST", "/x", chunked),
             b"0\r\nX-T: a\r\n", b"\r\n" + bare),
            ("404 to a head, then its trailer section cut in a name", encode("POST", "/x", chunked),
             b"2\r\n{}\r\n0\r\nX-", b"T: a\r\n\r\n" + bare),
            ("405 to a head, then its body", encode("PUT", "/api/v1/status", length), b"{}" + bare),
            ("405", encode("PUT", "/api/v1/status", cookie), bare),
            ("426", encode("GET", "/x", {**cookie, **UPGRADE}), bare),
            ("426 to a head, then its body", encode("GET", "/x", {**length, **UPGRADE}), b"{}" + bare),
            # The parser stops after an upgrade's head, so the next one waits in the buffer.
            ("426, in one read with half the next head", encode("GET", "/x", {**cookie, **UPGRADE}) + bare[:-9],
             bare[-9:])):
        client = Client()
        try:
            handlers = lose_plain_answer(client, lost)
            for piece in between:
                client.send(piece)
                time.sleep(0.2)
            expect_closed_without_an_answer(client, last, handlers)
        except AssertionError as error:
            failures.append(f"after a lost {name}: {error}")
        finally:
            client.close()
    check(not failures, "; ".join(failures))


def case_request_behind_a_cut_trailer_section_closes():
    """No answer was lost here: the 404 went out at the head, or none was tried yet, because the head and the start of
    the trailer section share a read. The end of that section then comes in one read with the next request. The
    server cannot tell this from a lost answer, and it would join the two requests."""
    head = encode("POST", "/x", {"Cookie": ADMIN, "Transfer-Encoding": "chunked"})
    trailer = b"0\r\nX-T: a\r\n"
    failures = []
    for name, pieces, answer in (("an answer at the head", (head, trailer), PLAIN_404),
                                 ("no answer yet", (head + trailer,), b"")):
        client = Client()
        try:
            for piece in pieces:
                client.send(piece)
                time.sleep(0.2)
            check(client.read_exact(len(answer)) == answer, "what the server sends for the head")
            expect_closed_without_an_answer(client, b"\r\n" + NEXT_REQUEST, stats()["handlers"])
        except AssertionError as error:
            failures.append(f"after {name}: {error}")
        finally:
            client.close()
    check(not failures, "; ".join(failures))


def case_lost_plain_answer_goes_out_without_another_request():
    """Line ends and the rest of a body start no request. The server sends the lost answer again, and the
    connection goes on. What arrived with the lost request must not be read twice, whatever it looks like."""
    inner = b"{}GET /api/v1/status HTTP/1.1\r\n\r\n"
    for lost, *between, rest in ((encode("GET", "/x"), b"\r\n"),
                                 (encode("GET", "/x") + b"\r\n", b"\r\n"),
                                 (encode("POST", "/x", body=b"{}"), b"\r\n"),
                                 (encode("POST", "/x", {"Content-Length": "2"}), b"{}"),
                                 (encode("POST", "/x", {"Content-Length": "4"}, b"{}"), b"{}"),
                                 (encode("POST", "/x", {"Content-Length": str(len(inner) + 2)}, inner), b"{}"),
                                 (encode("POST", "/x", {"Transfer-Encoding": "chunked"}),
                                  b"0\r\nX-T: a\r\n", b"\r\n")):
        client = Client()
        lose_plain_answer(client, lost)
        for piece in between:
            client.send(piece)
            time.sleep(0.2)
        client.send(rest)
        what = f"after {lost[-40:]!r}, then {rest!r}"
        answer = client.read_exact(len(PLAIN_404))
        check(answer == PLAIN_404, f"{answer!r} is not the lost answer {what}")
        check(client.request("GET", "/api/v1/status", {"Cookie": ADMIN}).status == 200, f"kept {what}")
        client.close()


# A send that returns -EAGAIN: the server swallows it, and holder and slot stay.

def stalled_response():
    """A client whose response stopped at a -EAGAIN, with pieces still to go.

    Nothing else may build a response here, so that a case can show which guard closes the client.
    """
    before = stats()["send_eagain"]
    client = Client()
    client.send(encode("GET", f"/probe/fail/{SENDS_BEFORE_SECOND_BODY_PIECE}"))
    time.sleep(0.2)
    client.eagain_before = before
    return client


def expect_closed_with_only_own_bytes(client):
    closed = client.is_closed_within(1.0)
    data = client.buffer
    client.close()
    check(stats()["send_eagain"] == client.eagain_before + 1, "the send must have returned -EAGAIN")
    check(b"B" * 4 not in data, f"another client's body reached this client: {data.count(b'B')} bytes")
    check(closed, "the client must be closed, and not left to the inactivity timer")
    # What had gone out before the failed send: the first piece, and nothing after it.
    check(data.count(b"A") == 1024, f"{data.count(b'A')} bytes of its own body")


def other_clients_response():
    response = one("GET", "/probe/other")
    check(response.body == b"B" * 4096, "the other client's own response")


def case_stalled_reader_byte_after_other_client():
    client = stalled_response()
    other_clients_response()
    client.send(b"\r\n")
    expect_closed_with_only_own_bytes(client)
    wait_for_settled()


def case_stalled_reader_request_after_other_client():
    client = stalled_response()
    other_clients_response()
    client.send(encode("GET", "/api/v1/status/x"))
    expect_closed_with_only_own_bytes(client)
    wait_for_settled()


def case_stalled_reader_same_request_after_other_client():
    client = stalled_response()
    other_clients_response()
    client.send(encode("GET", f"/probe/fail/{SENDS_BEFORE_SECOND_BODY_PIECE}"))
    expect_closed_with_only_own_bytes(client)
    wait_for_settled()


def case_stalled_reader_same_request_alone():
    """In this state the server keeps a new request's bytes in data_len, so this is seen too."""
    client = stalled_response()
    client.send(encode("GET", f"/probe/fail/{SENDS_BEFORE_SECOND_BODY_PIECE}"))
    expect_closed_with_only_own_bytes(client)
    wait_for_settled()


def send_split_request(client):
    """A whole next request in two reads, so that the first sets the parser back to headers."""
    request = encode("GET", f"/probe/fail/{SENDS_BEFORE_SECOND_BODY_PIECE}")
    client.send(request[:len(request) // 2])
    time.sleep(0.2)
    client.send(request[len(request) // 2:])


def case_stalled_reader_split_request_after_other_client():
    """The server takes this request's bytes off data_len again, so that alone cannot see it."""
    client = stalled_response()
    other_clients_response()
    send_split_request(client)
    expect_closed_with_only_own_bytes(client)
    wait_for_settled()


def case_stalled_reader_split_request_alone():
    client = stalled_response()
    send_split_request(client)
    expect_closed_with_only_own_bytes(client)
    wait_for_settled()


def send_dot_split_request(client):
    """A split request whose URL, appended to the old one, folds back to it.

    Zephyr v4.5.0 removes dot segments from the whole URL buffer when headers complete, so
    `/probe/fail/1` with `/../1` appended becomes `/probe/fail/1` again: same length, same content.
    """
    request = encode("GET", f"/../{SENDS_BEFORE_SECOND_BODY_PIECE}")
    client.send(request[:len(request) // 2])
    time.sleep(0.2)
    client.send(request[len(request) // 2:])


def case_stalled_reader_dot_split_request_after_other_client():
    """Only the store generation can see this one, so this is what removing it breaks."""
    client = stalled_response()
    other_clients_response()
    send_dot_split_request(client)
    expect_closed_with_only_own_bytes(client)
    wait_for_settled()


def case_stalled_reader_dot_split_request_alone():
    """Nothing can tell this from the server's own piece loop. It may resume its own response."""
    client = stalled_response()
    send_dot_split_request(client)
    closed = client.is_closed_within(1.0)
    data = client.buffer
    client.close()
    check(stats()["send_eagain"] == client.eagain_before + 1, "the send must have returned -EAGAIN")
    check(b"B" * 4 not in data, "only this client's own bytes")
    own = data.count(b"A")
    # Resumed, it misses the piece whose send failed: 1,024 before it and the 2,048 after it.
    check(own in (1024, 3072), f"its own body, either cut or resumed past the lost piece: {own} bytes")
    results["stalled_reader_dot_split_alone"] = {"closed": closed, "own_body_bytes": own}
    wait_for_settled()


def case_stalled_reader_byte_alone():
    client = stalled_response()
    client.send(b"\r\n")
    expect_closed_with_only_own_bytes(client)
    wait_for_settled()


def closed_after_trickling(client, request, piece):
    """Send `request`, trickle `piece`, and return when the server closed, or None."""
    client.buffer = b""
    started = time.monotonic()
    client.send(request)
    while time.monotonic() - started < 4 * INACTIVITY_S:
        try:
            if client.is_closed_within(HEADER_DEADLINE_S / 8.0):
                return time.monotonic() - started
            client.send(piece)
        except ConnectionError:
            return time.monotonic() - started
    return None


@contextlib.contextmanager
def stalled_reader_with_failing_sends(after_headers):
    """A client that still holds the route of a stopped response, while every send of the server fails.

    The response stopped after its headers had gone out, or before, which is what http1_headers_sent then says.
    """
    before = stats()["send_eagain"]
    arm = encode("GET", "/probe/fail-sends/1000")
    if after_headers:
        client = stalled_response()
        # Take what went out before the failed send, the headers and one piece, so that anything read later is an
        # answer that went out after it.
        while not client.buffer.endswith(b"A\r\n"):
            client.fill()
        other = Client()
        other.send(arm)
        time.sleep(0.2)
        other.close()
    else:
        client = Client()
        client.send(arm)
    time.sleep(0.2)
    client.eagain_before = before
    try:
        yield client
    finally:
        client.close()
        # The route is free only after the server has seen the close.
        wait_for_settled()
        # Its handler runs before its answer is sent, so this request ends the failures and is answered.
        check(one("GET", "/probe/fail-sends/0").status == 200, "the failures must end")


def expect_closed_at_the_header_deadline(closed_after):
    check(closed_after is not None, f"still open after {4 * INACTIVITY_S} s")
    check(HEADER_DEADLINE_S - 0.3 <= closed_after <= HEADER_DEADLINE_S + SLACK_S, f"closed after {closed_after:.2f} s")


def case_stalled_reader_trickled_body_closed_by_deadline():
    """The client still holds the route of its stopped response. The server answers its next request itself, so
    no callback runs for that body, and the hold must not end the header deadline."""
    client = stalled_response()
    closed_after = closed_after_trickling(client, encode("POST", "/y", {"Content-Length": "100000"}, b"x"), b"x")
    data = client.buffer
    client.close()
    wait_for_settled()
    check(PLAIN_405 in data, f"the server must have answered this request itself: {data[-80:]!r}")
    expect_closed_at_the_header_deadline(closed_after)
    results["stalled_reader_trickled_body_closed_s"] = round(closed_after, 2)


def stalled_reader_whose_next_request_gets_no_answer(name, request, piece):
    """No callback runs for `request`, and no answer to it goes out. The client still holds a route."""
    closed = {}
    for after_headers in (True, False):
        with stalled_reader_with_failing_sends(after_headers) as client:
            closed_after = closed_after_trickling(client, request, piece)
            sent = client.buffer
        closed["after_headers" if after_headers else "before_headers"] = closed_after
        check(sent == b"", f"no answer may have gone out: {sent[:80]!r}")
        check(stats()["send_eagain"] >= client.eagain_before + 3, "the server must have tried its own answer")
    for closed_after in closed.values():
        expect_closed_at_the_header_deadline(closed_after)
    results[name] = {when: round(closed_after, 2) for when, closed_after in closed.items()}


def case_stalled_reader_trickled_body_with_no_answer_sent_closed_by_deadline():
    """The server's own 405 never goes out, so nothing marks the request as answered."""
    stalled_reader_whose_next_request_gets_no_answer(
        "stalled_reader_405_not_sent_closed_s", encode("POST", "/y", {"Content-Length": "100000"}, b"x"), b"x")


UPGRADE = {"Connection": "Upgrade", "Upgrade": "x"}


def case_stalled_reader_upgrade_then_line_ends_closed_by_deadline():
    """The server sends its own 426 before it looks for a route, so no callback runs, although the path is below
    the held route and the route takes the method."""
    stalled_reader_whose_next_request_gets_no_answer(
        "stalled_reader_426_then_line_ends_closed_s", encode("GET", "/y", UPGRADE), b"\r\n")


def case_stalled_reader_upgrade_then_body_closed_by_deadline():
    stalled_reader_whose_next_request_gets_no_answer(
        "stalled_reader_426_then_body_closed_s", encode("GET", "/y", {**UPGRADE, "Content-Length": "100000"}, b"x"),
        b"x")


def case_stalled_reader_silent_is_closed_by_timer():
    client = stalled_response()
    started = time.monotonic()
    check(client.is_closed_within(INACTIVITY_S + SLACK_S), "the inactivity timer must close it")
    results["stalled_reader_closed_by_timer_s"] = round(time.monotonic() - started, 2)
    client.close()
    wait_for_settled()


def case_stalled_reader_does_not_block_others():
    client = stalled_response()
    other_clients_response()
    client.reset()
    wait_for_settled()
    response = one("GET", "/probe/fail/1000")
    check(response.body == b"A" * 4096, "the resource is free, and an unfailed response is whole")
    # Disarm what that request left, so that it cannot fall on a later case.
    response = one("GET", "/probe/fail/100000000")
    check(response.status == 200, "disarmed")


def case_upload_flow_control():
    """The flow control probe: back-pressure from a bounded worker costs every client a stall."""
    size = 32 * 1024
    with Pinger() as pinger:
        started = time.monotonic()
        response = one("POST", "/probe/upload", {"Content-Length": str(size)}, b"u" * size)
        elapsed = time.monotonic() - started
    check(response.status == 200, f"{response.status}")
    probe = response.json()
    check(probe["received"] == size and not probe["overflow"], f"{probe}")
    results["upload_probe"] = {
        "bytes": size, "elapsed_s": round(elapsed, 2), **probe, "other_client": pinger.summary(),
        "queue_bytes": 8 * 256, "chunk_ms": 5, "stall_every_chunks": 16, "stall_ms": 200}


CASES = [value for name, value in list(globals().items()) if name.startswith("case_")]


def print_image_log_tail(log_path, lines=IMAGE_LOG_TAIL_LINES):
    """The end of the image's output, after a failed case: CI keeps the job log, not this file."""
    text = pathlib.Path(log_path).read_text(encoding="utf-8", errors="replace").splitlines()
    print(f"--- last {min(lines, len(text))} of {len(text)} lines of the image output ({log_path})", flush=True)
    for line in text[-lines:]:
        print(f"image| {line}", flush=True)
    print("--- end of the image output", flush=True)


def start_server(executable, log):
    process = subprocess.Popen([str(executable)], stdout=log, stderr=subprocess.STDOUT)
    deadline = time.monotonic() + 60.0
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise SystemExit(f"the image exited with {process.returncode}")
        try:
            socket.create_connection((HOST, PORT), timeout=1.0).close()
            time.sleep(0.2)
            return process
        except OSError:
            time.sleep(0.2)
    process.kill()
    raise SystemExit("the image did not start listening")


def expect_start_refused(executable, log_path, results_path=None):
    """An image whose start must fail: it prints the failure and nothing listens on the port."""
    with open(log_path, "w", encoding="utf-8") as log:
        process = subprocess.Popen([str(executable)], stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 60.0
            printed = ""
            while time.monotonic() < deadline and "CRUX_WEB_" not in printed:
                time.sleep(0.2)
                printed = pathlib.Path(log_path).read_text(encoding="utf-8", errors="replace")
            # The server opens its listener on its own thread, after crux_web_start() returns.
            time.sleep(1.0)
            try:
                socket.create_connection((HOST, PORT), timeout=1.0).close()
                listening = True
            except OSError:
                listening = False
        finally:
            process.kill()
            process.wait()
    printed = pathlib.Path(log_path).read_text(encoding="utf-8", errors="replace")
    failures = 0
    for condition, message in (("CRUX_WEB_START_FAILED" in printed, "the start was not refused"),
                               ("CRUX_WEB_READY" not in printed, "the image reported ready"),
                               (not listening, f"something listens on {HOST}:{PORT}")):
        if not condition:
            failures += 1
            print(f"FAIL start_refused: {message}", flush=True)
    if not failures:
        print("PASS start_refused", flush=True)
    outcome = {"start_refused": {"start_failed_printed": "CRUX_WEB_START_FAILED" in printed,
                                 "ready_printed": "CRUX_WEB_READY" in printed,
                                 "listening": listening}}
    print(json.dumps(outcome, indent=2, sort_keys=True))
    if results_path:
        results_path.write_text(json.dumps(outcome, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("executable", type=pathlib.Path)
    parser.add_argument("--results", type=pathlib.Path)
    parser.add_argument("--only", default="")
    parser.add_argument("--expect-start-refused", action="store_true",
                        help="the image's start must fail, as for a bind text that is no address")
    args = parser.parse_args()
    if args.expect_start_refused:
        log = args.results.with_suffix(".log") if args.results else pathlib.Path("/tmp/web_http.log")
        return expect_start_refused(args.executable, log, args.results)
    selected = [case for case in CASES
                if not args.only or case.__name__[5:] in args.only.split(",")]
    failures = 0
    log_path = args.results.with_suffix(".log") if args.results else pathlib.Path("/tmp/web_http.log")
    with open(log_path, "w", encoding="utf-8") as log:
        process = start_server(args.executable, log)
        try:
            for case in selected:
                started = time.monotonic()
                try:
                    case()
                    print(f"PASS {case.__name__[5:]} ({time.monotonic() - started:.1f}s)", flush=True)
                except Exception as error:  # A failed case should not hide the others.
                    failures += 1
                    print(f"FAIL {case.__name__[5:]}: {type(error).__name__}: {error}", flush=True)
                    log.flush()
                    print_image_log_tail(log_path)
                # Slots held by an earlier case end within the inactivity timer.
                time.sleep(INACTIVITY_S + 0.5 if failures else 0.1)
            if process.poll() is not None:
                failures += 1
                print(f"FAIL the image exited with {process.returncode}", flush=True)
        finally:
            process.kill()
            process.wait()
    print(json.dumps(results, indent=2, sort_keys=True))
    if args.results:
        args.results.write_text(json.dumps(results, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(f"{len(selected) - failures} of {len(selected)} cases passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
