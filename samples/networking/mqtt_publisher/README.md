# MQTT publisher over TLS

## Overview

This sample shows a firmware developer how to publish an MQTT message over TLS (Transport Layer Security).
It uses Zephyr's own [MQTT client](https://docs.zephyrproject.org/latest/connectivity/networking/api/mqtt.html) and TLS sockets with Mbed TLS; Crux adds no MQTT interface.
The board image is compile-only: there is no physical test evidence for it.

The application sets a static address, connects to one broker, publishes one message with QoS 1, waits for its acknowledgement and disconnects.
It reports success once the broker acknowledged the message, also if the disconnect fails.

- It verifies the broker certificate against one CA certificate, and the name in it. It connects to no broker that fails either check.
- It accepts TLS 1.2 and TLS 1.3. The image holds no plaintext fallback: a failed handshake ends the attempt.
- Every wait has a limit ([Configuration](#configuration)). Zephyr's ready-made TLS transport for MQTT has no limit on sending, so the publisher supplies its own (`CONFIG_MQTT_LIB_CUSTOM_TRANSPORT`).

| Part | Folder | Runs on |
| --- | --- | --- |
| Zephyr application | [`zephyr/`](zephyr/CMakeLists.txt) | `mimxrt1060_evk@B//qspi`, on an isolated network with a broker at `192.168.77.1`; the board takes `192.168.77.2/24` |
| Publisher | [`zephyr/src/publisher.c`](zephyr/src/publisher.c) | Compiled by the application and by the test `tests/native/mqtt_publisher` |

## Requirements

- The west workspace from `scripts/bootstrap-zephyr.sh`, with the `mbedtls` and `tf-psa-crypto` projects, and the `openssl` command.
- To run the image: an EVKB, an isolated network and an MQTT broker with TLS. Programming a board is a separate, approved procedure (see the [Build and Integration Guide](../../../docs/build.md)).

## Building and running

Build and run the test on `native_sim`, against a broker that the test starts on `127.0.0.1`. `target` in place of `native` builds the board image only:

```sh
scripts/test-mqtt-publisher.sh native
```

Build the board image with your broker's CA certificate and name:

```sh
west build -b 'mimxrt1060_evk@B//qspi' -d build/zephyr/mqtt-publisher samples/networking/mqtt_publisher/zephyr -- \
    -DDTC_OVERLAY_FILE=$PWD/samples/boards/nxp/mimxrt1060_evk/common/network.overlay \
    '-DCONFIG_CRUX_SAMPLE_MQTT_CA_FILE="/path/to/ca.crt"' \
    '-DCONFIG_CRUX_SAMPLE_MQTT_BROKER_NAME="broker.example.com"'
```

Without a CA file, the build makes a test CA, and `broker.crt` and `broker.key` for a test broker, in `mqtt_credentials/` of the build folder.
Use these on an isolated test network only, because the key is not protected. A clean build makes new ones, which an older image does not trust.

Twister runs `crux.sample.networking.mqtt_publisher` only when the `crux_mqtt_tls_broker` fixture is supplied; otherwise it only builds it.

## Configuration

The broker's address, port and name, the client identifier, the topic and the CA file are options in [`zephyr/Kconfig.publisher`](zephyr/Kconfig.publisher).

| Step | Limit | Option |
| --- | --- | --- |
| Ethernet link | 10 s | Fixed in [`zephyr/src/main.c`](zephyr/src/main.c); the attempt then goes on without a link and fails |
| TCP connection | 3 s | `CONFIG_NET_SOCKETS_CONNECT_TIMEOUT` |
| TLS handshake | 10 s | `CONFIG_NET_SOCKETS_TLS_CONNECT_TIMEOUT` |
| Sending each MQTT packet (connect, message, disconnect), and each reply (connection, acknowledgement) | 5 s | `CONFIG_CRUX_SAMPLE_MQTT_REPLY_TIMEOUT_MS` |

## Sample output

```text
NETIF admin=1 link=2 address=1
MQTT publish=0
```

A negative `publish` value is the errno of the step that failed, such as `-116` (`ETIMEDOUT`) for a limit that passed.

## Limits

- **Certificate dates are not checked.** The image has no clock, so an expired broker certificate is accepted. A product needs a trusted time source and `CONFIG_MBEDTLS_HAVE_TIME_DATE`. Revocation is not checked either.
- **Certificate provisioning is not covered.** The CA certificate is part of the image, so a new CA needs a new image. The sample has no client certificate, user name or password, so the broker cannot identify the device.
- **Reconnection is not covered.** The sample makes one attempt and sends no keep-alive messages, so it is not a long-lived connection. After a timeout the broker may still have received the message.
- **The payload is a fixed text**, not a payload format.
- The TLS profile is P-256, ECDSA and AES-128-GCM. A broker with an RSA certificate needs more options in [`zephyr/mqtt_tls.conf`](zephyr/mqtt_tls.conf).
