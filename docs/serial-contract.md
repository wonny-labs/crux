# Portable Serial contract

**Freeze notice.** Serial is frozen for new product code: no new features and no real-time extension. New product code uses the environment's own UART interface; see [Choosing an API](choosing-an-api.md). This adds no promise and removes none. The contract below and its tests and evidence stay as they are, and existing users keep working. The application template's [domain include check](../templates/product/README.md#check-the-whole-product-repository) rejects the header in a product's domain. The reasons, the exemptions and the opt-in compiler warning are the same as for Thread and Sync ([Freeze for new product code](thread-sync.md#freeze-for-new-product-code)). Serial's own future is decided separately from Thread and Sync, because `cli` uses Serial (R3 of [ADR-0003](decisions/0003-p9-result-services-keep-narrow-thread-sync.md)).

For existing users of `<crux/serial.h>`: this page is the normative contract of its four functions.
The [validation record](serial-validation.md) identifies the implementation and evidence,
and the [Serial design](design/serial-design.md) gives the reasons.

`crux::serial` exposes only Crux Base, C17-compatible values and caller buffers.
Component-owned common code validates configuration, generations and admission;
private Linux TTY and Zephyr interrupt UART providers own native execution.
There is no new OSAL or public callback/event/thread facility.

## Public functions

Owned header: `components/serial/include/crux/serial.h`; target: `crux::serial`.
C17 with C++17-compatible declarations; only standard integer/size types and
`<crux/status.h>` in the public header.

```c
typedef uint32_t crux_serial_port_t; /* Project-defined logical ID; zero is valid. */
typedef struct { uint32_t slot; uint32_t generation; } crux_serial_t;
typedef enum {
    CRUX_SERIAL_PARITY_NONE,
    CRUX_SERIAL_PARITY_EVEN,
    CRUX_SERIAL_PARITY_ODD
} crux_serial_parity_t;
typedef struct {
    uint32_t baud_rate;
    uint8_t data_bits;
    uint8_t stop_bits;
    crux_serial_parity_t parity;
} crux_serial_config_t;

crux_status_t crux_serial_open(crux_serial_port_t port,
                               const crux_serial_config_t *config,
                               crux_serial_t *out);
crux_status_t crux_serial_read(crux_serial_t serial, void *buffer, size_t capacity,
                               uint32_t timeout_ms, size_t *transferred);
crux_status_t crux_serial_write(crux_serial_t serial, const void *buffer, size_t size,
                                uint32_t timeout_ms, size_t *transferred);
crux_status_t crux_serial_close(crux_serial_t *serial);
```

```c
const crux_serial_config_t config = {.baud_rate = 115200, .data_bits = 8, .stop_bits = 1,
                                     .parity = CRUX_SERIAL_PARITY_NONE};
crux_serial_t serial;
size_t sent = 0;
size_t received = 0;
char reply[4];

if (crux_serial_open(0, &config, &serial) == CRUX_OK) {
    (void)crux_serial_write(serial, "ping", 4, 100, &sent); /* may send fewer bytes */
    /* Close discards bytes still queued for TX, so read the peer's reply first. */
    (void)crux_serial_read(serial, reply, sizeof(reply), 100, &received);
    (void)crux_serial_close(&serial);
}
```

Callers preserve
buffers until return and implement framing, transaction identity and any retry
policy themselves.

### Configuration and binding

- Configure on open; no live reconfiguration. Supported requests:
  baud 9600/19200/38400/57600/115200; 7/8 data bits; 1/2 stop bits; none/even/odd
  parity. A provider must reject an unavailable combination with NOT_SUPPORTED,
  never silently substitute. The baseline setting is **115200, 8N1, no flow control**.
  Physical qualification is setting-specific. Zero baud, invalid parity enum, data bits other than 7/8 or
  stop bits other than 1/2 are INVALID_ARGUMENT. Other nonzero baud rates outside
  the listed set are NOT_SUPPORTED.
  Settings inside that set may succeed before physical qualification; this does
  not qualify their electrical behaviour. Unsupported native combinations still
  fail explicitly rather than silently falling back.
- Raw binary bytes: no line editing, echo, newline translation or software flow
  control. Hardware flow control, RS-485/half-duplex, break/modem-control and 9-bit
  operation are unsupported. No USB CDC, SPI/I2C/CAN or DMA requirement.
- Project/native composition binds immutable logical IDs to UART devices or owned
  Linux TTY paths before first use. No public device pointers, paths or registration
  API; no automatic probing/opening of a host device. Missing binding is
  INVALID_ARGUMENT; configured device absent/unready is NOT_READY.

### Lifetime, ownership and concurrency

- Task/thread context only; callbacks, public asynchronous buffer borrowing and ISR
  calls are outside the contract. UART is an asynchronous byte stream electrically;
  the application API is synchronous with bounded waiting.
- One open owner per bound physical device. Duplicate open is BUSY. Aliased IDs
  must not bypass this rule. Handle representation is reserved; zero is invalid,
  retired copies are INVALID_STATE, generation exhaustion retires a slot safely.
  Generation values never wrap into stale-handle validity.
- Open writes the output only on success and leaves it unchanged on failure. A
  successful open must not overwrite an unrelated live handle. Failed native
  configuration is not claimed to roll back; keep a device unavailable if cleanup
  cannot establish safe ownership/state.
- One read and one write may overlap (full duplex). A second operation in the same
  direction returns BUSY; it does not queue behind the active caller. Metadata
  admission contention may also return BUSY. No application-wide serialization or
  dependency on `crux::thread`/`crux::sync` is introduced.
- Close while a call is admitted returns BUSY and preserves the handle/resources.
  Caller stops new calls and serializes writes to the handle variable. Close does
  not cancel somebody else's waiting call.
- **Close is abortive, not a drain or delivery acknowledgement.** It discards
  provider-buffered RX/TX and detaches callbacks; bytes already in hardware/on the
  wire cannot be recalled. Successful cleanup clears the handle. Native cleanup
  error returns IO and also consumes the handle; do not retry a potentially reused
  descriptor. Quarantine an uncertain binding until composition can re-establish
  its safe state. For a valid handle, BUSY preserves the live resource; argument
  and stale-handle validation failures perform no teardown.

### Transfers, deadlines and errors

- Buffers are borrowed only until return. Write copies accepted bytes into
  provider/native storage; caller may then reuse its buffer. Read writes only the
  returned prefix. Mandatory `transferred` is set to zero before validation when
  its pointer is valid. Caller supplies non-overlapping valid buffer/count storage.
- For nonzero requests, OK means `1 <= transferred <= requested`; short progress
  is normal, not TIMEOUT. Return after progress rather than filling an entire
  request. Errors report zero transferred and preserve the receive buffer. No
  record boundaries, exact-length exchange, retransmission or rollback is provided.
- Check known faults before commitment. Once a positive prefix is accepted/copied,
  return OK with that count even if a fault is subsequently observed; latch the
  later fault for the next call. Never report zero for an already committed prefix
  or invite its retransmission by returning TIMEOUT/IO after that commitment.
- A successful write acknowledges **acceptance into a bounded transmit queue**,
  not wire completion or peer receipt. Application framing/acknowledgement owns
  delivery. Pending data may be lost on abortive close or a later device fault.
  A public drain/flush API is deferred unless an actual consumer requires it.
- Zero-length I/O is a validated OK/zero no-op; null data is allowed only then.
  Null output count/config/handle pointers are INVALID_ARGUMENT. Unknown handle is
  INVALID_STATE; null close pointer is INVALID_ARGUMENT.
- `timeout_ms == 0` is a nonblocking poll: no progress or metadata contention ->
  BUSY. `1..INT32_MAX` is one monotonic functional budget from entry, including
  admission/waits; larger values -> OUT_OF_RANGE. No forever sentinel. Spurious
  wake-ups and EINTR never restart the budget. A wait which returned TIMEOUT
  cannot later commit bytes during cleanup. Check expiry before a new commit.
- Finite expiry without progress -> TIMEOUT. No-data on a UART is not EOF. Linux
  `read == 0` alone does not prove disconnection; inspect its native poll/error
  conditions. An observed device/hangup/transfer error -> IO. A silent or physically
  unplugged UART peer can merely time out: no generic cable-presence detection.
- Report observed RX overflow or native framing/parity/overrun errors as IO, not
  successful binary data. A detected stream-loss/device fault latches a failed
  instance until close/reopen; no silent recovery over an unknown gap. Native
  ports must document what their driver can actually detect. This is not a
  checksum, protection against all unreported wire corruption or Linux PTY proof
  of electrical UART errors.
- NOT_SUPPORTED covers unavailable driver/configuration features; NO_RESOURCES
  covers slot/native-resource exhaustion; IO covers remaining native failures.
  Do not invent new public result codes. Before commitment, check arguments,
  lifetime/admission, known device faults and expiry, then attempt progress.
  Positive commitment is authoritative; a later fault affects subsequent calls.
- Functional wait bounds are not strict whole-call/WCET guarantees: scheduling and
  safe final bookkeeping may delay return. Open/configuration and close/native
  teardown have no public timed-operation guarantee. Keep native waits outside
  metadata/spin locks and disclose any native lifecycle latency limitation.
- An error that the native driver does not report cannot be inferred. UART wire
  disconnection usually has no observable hangup signal. Linux qualified PTY HUP
  differs from electrical UART disconnect.

## Composition

Logical port 0 must be explicitly bound by native composition. Linux binds once
before concurrent use and checks native TTY identity/exclusivity; Zephyr binds
`crux-serial0` and rejects missing/unsupported static resources and known Console,
Shell, UART Logging, management and Bluetooth owners at build time. Only native_sim
UART emulators and, on any board, enabled nodes of a reviewed UART driver selected by
compatible (`nxp,lpuart`) are admitted; no board, SoC or revision is checked, and a board
accepted this way is not qualified. UART sharing is
unsupported and is not required by the platform validation plan. `CRUX_SERIAL_PROVIDER` defaults to `host`
or `zephyr` in the respective native composition; other or empty selections fail
configuration. Linux dynamic TTY binding remains a runtime bootstrap responsibility.
Direct unregistered native clients violate this composition rule.
`device_is_ready()` and callback installation are not ownership proofs.

The EVKB composition uses LPUART3, on the existing `arduino_serial` pin group AD_B1_06 TX /
AD_B1_07 RX, and retains LPUART1 diagnostics. The board also aliases LPUART3 as
`m2_hci_bt_uart`, so it is not automatically a free port. Pin conflicts are a
fact of the board, and Crux Serial checks none: the EVKB composition
(`tests/serial_consumer/zephyr/CMakeLists.txt`) refuses an enabled CSI node with Serial on
LPUART3 or LPUART8, which share pins with CSI on the EVK, and another board's pin conflicts
are the product's to review. Electrical pin/connector suitability remains unverified.

## Providers

**Linux:** private POSIX TTY port with nonblocking descriptor, explicit raw
termios settings and `poll`/monotonic remaining budget. Trusted
private composition code binds each port once, before first use, as the File
component's Linux port binds its root.
Request TTY exclusivity before configuration, reject duplicate device identities
and preserve/restore native settings where safe. Kernel exclusivity does not
revoke already-open descriptors or control arbitrary external programs; the host
composition must own its dedicated test TTY. Never claim universal OS-wide locking.

**Zephyr:** private interrupt-driven UART, native ring buffers, kernel wait/signals
and short ISR-safe protection. No UART poll-out in the finite-wait path and no
FIFO calls from thread context where the native API requires ISR context. No DMA
or new worker thread. Static per-port storage/callback context survives retirement;
native callback remains a per-device service routine, not a session/operation
closure. Serialize its native accesses with the port's retirement gate; it
returns harmlessly during closed/configuring state and references no retired
session or caller buffer. Native drivers can invoke an earlier cached callback
after detach, so detach is not proof of quiescence. A late invocation after reopen
may only service the current device state through the permanent context and gate.
Check native errors even when RX/TX-pending reports no work. Native ISR work and
copied chunks remain bounded for the selected driver/profile. Do not reuse
console TTY overflow/output policy.

## Limits

Zephyr uses **one logical port and 256-byte RX and TX rings**, plus metadata and kernel resources. Linux staging/copy
chunks are bounded to 256 bytes; kernel TTY queues have separate native bounds,
not a claimed 256-byte total capacity. These are current resource
limits, not permanent platform maxima or guaranteed sustained throughput.
Close/reopen does not create a wire-level message epoch: bytes already in native
hardware or in transit can remain. The consumer's transaction identity/framing
must reject an old response rather than relying on close as a protocol reset.
Zephyr closes with a bounded native RX discard (at most 1024 bytes); continuous
incoming traffic that exhausts it yields IO and quarantine rather than unbounded
cleanup.

A setting that native readback cannot establish returns NOT_SUPPORTED. The supported set is not
physical qualification of every combination; no physical UART test exists ([validation](serial-validation.md)).
There is no claim of full POSIX Serial conformance, production stress or indefinite soak
testing, an exhaustive electrical matrix or a worst-case execution time.

Not supported: RS-485, USB CDC, DMA/async UART, modem/break control, dynamic port
registry, flush/drain, persistent configuration, automatic retries and protocol
resynchronisation.
