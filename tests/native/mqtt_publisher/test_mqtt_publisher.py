#!/usr/bin/env python3
"""Run the native_sim image of the MQTT publisher against a small MQTT 3.1.1 broker on 127.0.0.1.

    test_mqtt_publisher.py credentials FOLDER     make the test certificates, before the image is built
    test_mqtt_publisher.py run IMAGE FOLDER       run every case

The image is built with FOLDER/trusted/ca.crt as its CA. The broker handles one connection, records what the
client sent, and misbehaves as the case says. It needs python3 and the openssl command only.
"""
import errno
from pathlib import Path
import re
import socket
import ssl
import struct
import subprocess
import sys
import threading
import time
import unittest

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "samples/networking/mqtt_publisher/zephyr"))
import credentials  # noqa: E402  the sample's own generator

PORT = 18883
NAME = "broker.test"
CONNECT, CONNACK, PUBLISH, PUBACK, DISCONNECT = 1, 2, 3, 4, 14
IMAGE = FOLDER = None


def receive(stream, size):
    data = bytearray()
    while len(data) < size:
        part = stream.recv(size - len(data))
        if not part:
            raise ConnectionError("the client closed the connection")
        data += part
    return data


def read_packet(stream):
    """One MQTT control packet as (type, flags, body): MQTT 3.1.1 section 2.2."""
    first = receive(stream, 1)[0]
    size = shift = 0
    while True:
        byte = receive(stream, 1)[0]
        size |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return first >> 4, first & 0x0F, receive(stream, size)
        shift += 7


def text(body):
    size = int.from_bytes(body[:2], "big")
    return body[2:2 + size], body[2 + size:]


class SlowStream:
    """Reads about 3 MB/s, so that the client can always send a little more, but not all of it in time."""

    def __init__(self, stream):
        self.stream, self.count = stream, 0

    def recv(self, size):
        part = self.stream.recv(size)
        self.count += len(part)
        if self.count >= 65536:
            self.count = 0
            time.sleep(0.02)
        return part


class Broker(threading.Thread):
    """Accepts one connection. mode: serve, plaintext, silent, no-connack, refuse, no-puback, close,
    slow (serves, but reads slowly), or puback-reset (acknowledges the message and resets the connection)."""

    def __init__(self, mode="serve", chain="trusted/broker", version=None):
        super().__init__(daemon=True)
        self.mode, self.version = mode, None
        self.packets, self.raw, self.error = [], b"", None
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.load_cert_chain(FOLDER / f"{chain}.crt", FOLDER / f"{chain}.key")
        if version:
            self.context.minimum_version = self.context.maximum_version = version
        if mode == "no-connack":
            # A TLS 1.3 session ticket with no data after it makes zsock_poll spin on the native socket offload:
            # nsos_adapt_poll_update() of Zephyr v4.5.0 keeps an old POLLIN when nothing is left to read, and
            # simulated time then stands still. Zephyr's own TCP checks its receive queue again instead.
            self.context.num_tickets = 0
        self.listener = socket.create_server(("127.0.0.1", PORT))
        self.listener.settimeout(20)
        self.start()

    def run(self):
        try:
            peer, _ = self.listener.accept()
            with peer:
                peer.settimeout(10)
                self.serve(peer)
        except (OSError, ConnectionError) as error:
            self.error = error
        finally:
            self.listener.close()

    def finish(self):
        """Ends the wait for a client that never connected, and waits for the broker's own end."""
        try:
            self.listener.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass  # already closed
        self.join(15)

    def serve(self, peer):
        if self.mode in ("plaintext", "silent"):
            if self.mode == "plaintext":
                peer.sendall(bytes([CONNACK << 4, 2, 0, 0]))
            while part := peer.recv(4096):
                self.raw += part
            return
        with self.context.wrap_socket(peer, server_side=True) as stream:
            self.version = stream.version()
            self.packets.append(read_packet(stream))
            if self.mode == "close":
                return
            if self.mode != "no-connack":
                stream.sendall(bytes([CONNACK << 4, 2, 0, 5 if self.mode == "refuse" else 0]))
            source = SlowStream(stream) if self.mode == "slow" else stream
            while True:
                kind, flags, body = read_packet(source)
                self.packets.append((kind, flags, body))
                if kind == PUBLISH and self.mode in ("serve", "slow", "puback-reset"):
                    _, rest = text(body)
                    stream.sendall(bytes([PUBACK << 4, 2]) + rest[:2])
                if kind == PUBLISH and self.mode == "puback-reset":
                    stream.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                    stream.close()
                    return


class MqttPublisher(unittest.TestCase):
    def publish(self, broker=None, *arguments):
        """Runs the image once. Returns the printed result and the seconds it took."""
        start = time.monotonic()
        done = subprocess.run([str(IMAGE), *arguments], capture_output=True, text=True, timeout=60)
        elapsed = time.monotonic() - start
        if broker:
            broker.finish()
            self.assertFalse(broker.is_alive())
        found = re.search(r"^MQTT publish=(-?\d+)\r?$", done.stdout, re.MULTILINE)
        self.assertIsNotNone(found, done.stdout + done.stderr)
        result = int(found[1])
        self.assertEqual(done.returncode, int(result != 0))
        return result, elapsed

    def check_message(self, broker):
        self.assertEqual([packet[0] for packet in broker.packets], [CONNECT, PUBLISH, DISCONNECT])
        protocol, rest = text(broker.packets[0][2])
        self.assertEqual((protocol, rest[0]), (b"MQTT", 4))
        self.assertEqual(rest[1], 0x02, "clean session, no will, no password")
        self.assertEqual(text(rest[4:])[0], b"crux-mqtt-publisher")
        _, flags, body = broker.packets[1]
        self.assertEqual(flags, 0x02, "QoS 1, not a duplicate, not retained")
        topic, rest = text(body)
        self.assertEqual((topic, rest[2:]), (b"crux/sample", b"Hello from Crux"))

    def test_publishes_one_message_over_tls_1_3(self):
        broker = Broker(version=ssl.TLSVersion.TLSv1_3)
        self.assertEqual(self.publish(broker)[0], 0)
        self.assertEqual(broker.version, "TLSv1.3")
        self.check_message(broker)

    def test_publishes_one_message_over_tls_1_2(self):
        broker = Broker(version=ssl.TLSVersion.TLSv1_2)
        self.assertEqual(self.publish(broker)[0], 0)
        self.assertEqual(broker.version, "TLSv1.2")
        self.check_message(broker)

    def check_refused_before_mqtt(self, broker):
        result, _ = self.publish(broker)
        self.assertLess(result, 0)
        self.assertNotEqual(result, -errno.ENOSYS)
        self.assertEqual(broker.packets, [])
        # The TLS layer refused it, not a missing connection or a broker that failed by itself.
        self.assertIsInstance(broker.error, ssl.SSLError)

    def test_refuses_a_certificate_of_another_ca(self):
        self.check_refused_before_mqtt(Broker(chain="other/broker"))

    def test_refuses_a_certificate_for_another_name(self):
        self.check_refused_before_mqtt(Broker(chain="trusted/wrong-name"))

    def test_never_sends_mqtt_in_plaintext(self):
        broker = Broker("plaintext")
        self.assertLess(self.publish(broker)[0], 0)
        self.assertEqual(broker.raw[:1], b"\x16", "the first bytes are not a TLS handshake record")
        self.assertNotIn(b"MQTT", broker.raw)

    def test_connect_fails_without_a_broker(self):
        result, elapsed = self.publish()
        self.assertEqual(result, -errno.ECONNREFUSED)
        self.assertLess(elapsed, 5)

    def check_deadline(self, broker, expected, shortest, longest):
        result, elapsed = self.publish(broker)
        self.assertEqual(result, -errno.ETIMEDOUT)
        self.assertEqual([packet[0] for packet in broker.packets], expected)
        self.assertGreater(elapsed, shortest)
        self.assertLess(elapsed, longest)

    def test_deadline_on_a_silent_tls_handshake(self):
        self.check_deadline(Broker("silent"), [], 1.5, 6)

    def test_deadline_on_the_connection_reply(self):
        self.check_deadline(Broker("no-connack"), [CONNECT], 0.8, 5)

    def test_deadline_on_the_acknowledgement(self):
        self.check_deadline(Broker("no-puback"), [CONNECT, PUBLISH], 0.8, 5)

    def test_deadline_covers_the_whole_message_to_a_slow_broker(self):
        broker = Broker("slow")
        result, _ = self.publish(broker, "--payload-size=33554432")
        self.assertEqual(result, -errno.ETIMEDOUT)
        self.assertEqual([packet[0] for packet in broker.packets], [CONNECT])

    def test_succeeds_when_the_broker_leaves_after_the_acknowledgement(self):
        broker = Broker("puback-reset")
        self.assertEqual(self.publish(broker)[0], 0)
        self.assertEqual([packet[0] for packet in broker.packets], [CONNECT, PUBLISH])

    def test_reports_a_refused_connection(self):
        broker = Broker("refuse")
        self.assertEqual(self.publish(broker)[0], -errno.ECONNREFUSED)
        self.assertEqual([packet[0] for packet in broker.packets], [CONNECT])

    def test_reports_a_broker_that_closes(self):
        broker = Broker("close")
        result, elapsed = self.publish(broker)
        self.assertLess(result, 0)
        self.assertNotEqual(result, -errno.ENOSYS)
        self.assertLess(elapsed, 5)


def main():
    global IMAGE, FOLDER
    if len(sys.argv) == 3 and sys.argv[1] == "credentials":
        folder = Path(sys.argv[2])
        credentials.generate(folder / "trusted", {"broker": NAME, "wrong-name": "other.test"})
        credentials.generate(folder / "other", {"broker": NAME})
        return
    if len(sys.argv) != 4 or sys.argv[1] != "run":
        sys.exit(__doc__)
    IMAGE, FOLDER = Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve()
    unittest.main(argv=sys.argv[:1], verbosity=2)


if __name__ == "__main__":
    main()
