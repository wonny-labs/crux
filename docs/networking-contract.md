# Qualified portable networking slice

Status: selected architecture approved by the user on 22 October 2026 for
[Issue #28](https://github.com/wonny-labs/crux/issues/28). Support claims
are limited to the configurations and results in [software evidence](evidence/m5-networking-software.md).
Physical acceptance remains pending. The approved [design proposal](plans/m5-networking-proposal.md)
records alternatives and rationale; this document describes consumer use.

## Boundary and composition

`crux::sockets` publishes a qualified standard-interface profile, without wrapper
functions or another stack. `crux::netif` supplies `<crux/netif.h>` and existing
base statuses. Use these targets instead of implementation targets or private
include directories. Host builds select libc; Crux Zephyr composition selects
native providers and the required POSIX options. Firmware and runtime consumer
source uses the same standard headers/public contracts on both environments:
no Zephyr/NXP names, platform conditionals or provider calls.

Netif owns its native implementations in `components/netif/ports/linux/` and
`components/netif/ports/zephyr/`. The Zephyr module delegates native build
definitions to the component's `ports/zephyr/CMakeLists.txt`; the provider remains
registered in the final image independently of the portable usage target.
Sockets owns only its declaration shim and native build definition in
`components/sockets/ports/zephyr/`; the Linux usage target needs no wrapper.

The reference firmware consumer is `samples/networking/echo_client/common/client.c`. A separately
written runtime-shaped adapter lives in `tests/networking/runtime_port.c`.
Neither establishes complete compatibility with a third-party runtime. Test peer
servers are fixture code outside the supported client API. Native stack startup,
addressing, threads, driver correction and resource inspection are controlled
composition/test responsibilities. Historical integration probe health and network source and physical evidence
remain unchanged and do not qualify this new portable path.

## Socket profile

| Area | Supported contract |
| --- | --- |
| Protocols | IPv4 TCP client and connected unicast UDP; one owner per descriptor |
| Headers | `sys/socket.h`, `netinet/in.h`, `arpa/inet.h`, `poll.h`, `fcntl.h`, `unistd.h`, `errno.h`, `time.h`, and ISO C |
| Address | Numeric IPv4 `inet_pton`, `htons`/`ntohs`, `sockaddr_in` and required standard types |
| Lifecycle | `socket`, `fcntl(F_GETFL/F_SETFL, O_NONBLOCK)`, `connect`, `close` |
| Communication | `send` and `recv`, flags zero, nonblocking descriptors |
| Readiness | `poll` with finite nonnegative millisecond timeout; IN/OUT/ERR/HUP/NVAL |
| Connect outcome | EINPROGRESS then writable/error readiness followed by `getsockopt(SOL_SOCKET, SO_ERROR)`; read outcome once |
| Elapsed time | `clock_gettime(CLOCK_MONOTONIC)` solely for networking deadlines |

Native and Host errors are `-1` plus symbolic `errno`; numeric values differ.
A poll result means an operation can be attempted, not that it succeeded. Poll
HUP/ERR must lead to the actual operation or SO_ERROR. Operations can still
return EAGAIN/EWOULDBLOCK after readiness; retry EINTR and would-block only while
one overall deadline remains. SO_ERROR clear-on-read parity is **not** promised:
pinned Zephyr returns its saved connection error without clearing it.

Only thread context is supported. No concurrent descriptor close/use, sharing,
thread cancellation or cross-thread shutdown contract is qualified. Callers own
buffers for each synchronous operation. A successful send reports local
acceptance, not remote receipt. Resource exhaustion is a recoverable error;
capacity and reclamation are provider/configuration dependent.

TCP permits short positive send/receive results. Application framing advances
by that count and shares the existing deadline; receive zero is orderly EOF.
The example requires exactly 32 echoed bytes and treats early EOF as
ECONNRESET for that protocol. A zero-length TCP request is not an EOF probe.

Connected UDP sends one whole datagram or fails. Zero-length datagrams are valid,
and a receive result of zero is not TCP EOF. Receives consume one datagram;
excess bytes are discarded. This slice does not promise original-length
reporting for truncated input. Applications must declare a maximum protocol
payload and use a guard byte or another approved protocol bound. The example's
33-byte receive rejects every length other than its required 32 bytes; oversized
and zero-length input are protocol errors, not malformed socket semantics.

Close is attempted once, including after timeout, EOF and connect failure.
An error does not establish that the numeric descriptor remains owned; it may
already have been released/reused. Never blindly retry it. The example reports
`cleanup_uncertain=1` on close failure. Native pool/context observation is
separate qualification evidence, not a public ownership API. Socket reuse or
automatic reconnection after failure is not promised: close and create a fresh
socket according to application policy.

### Deadlines and Linux SIGPIPE

The example accepts a finite positive operation budget and uses a single
monotonic deadline across connect/send/receive. Positive sub-millisecond poll
remainders round upward; poll intervals clamp at INT_MAX. Interruptions and
would-block cannot renew the budget. Timeout zero in the standard poll profile
is a nonblocking observation; the sample exchange rejects zero/negative budgets.
No general clock framework, scheduling guarantee, interrupt-latency bound or
portable worst-case close/allocation time is introduced.

Linux executable composition must install its documented SIGPIPE policy before
using this profile. The provided Host executable and Host test composition
explicitly install `sigaction(SIGPIPE, SIG_IGN)`; reusable socket/netif code does
not change signal disposition. This affects the whole process and is an explicit
integration requirement for an independent consumer. Sending after peer closure
must return an error without killing that process. Zephyr uses its native socket
error behaviour. Flags such as MSG_NOSIGNAL are not silently added to common
consumer code. Consumers unable to accept this policy require a new contract
review rather than a hidden platform branch.

## Primary Network Interface observation

`crux_netif_get_status(crux_netif_status_t *out)` observes one composition-selected
primary interface. Null returns INVALID_ARGUMENT. Missing/uninitialised interface
returns NOT_READY, observation failure IO; all errors leave output unchanged.
Successful output is caller-owned and contains no native pointers:

- `administrative_up`: configured administrative state.
- `link`: UNKNOWN, DOWN or UP; UNKNOWN never means up.
- `ipv4_available`: a selected eligible configured address exists.
- `ipv4_address[4]`: network-order octets, zero when unavailable.

Address eligibility excludes unspecified/0-prefix, multicast/reserved high
addresses, limited/directed broadcast, the subnet's network address (an all-zero
host part, up to /30), IPv4 link-local, and tentative/duplicate states where the
provider reports them. /31 point-to-point and /32 endpoints are not incorrectly
classified as directed broadcasts or network addresses. Selection is the lowest
eligible address in network byte order when several exist; this is an observation
policy, not multiple-interface management or source-address selection.

Availability is independent of admin/carrier state and remains true while down
if an eligible address remains configured. The snapshot implies neither routing,
socket binding nor peer reachability. Calls do not wait for link/address
acquisition; snapshots are best-effort and can be stale immediately. Independent
thread callers are supported, but no atomic transaction with native state changes
or real-time duration is guaranteed.

Linux defaults to composition setting `CRUX_NETIF_HOST_INTERFACE=lo` (CMake cache).
It uses a per-call getifaddrs snapshot, with native allocation released on return.
Loopback carrier follows its administrative state; other interface carrier is
UNKNOWN. Standard getifaddrs does not expose per-address duplicate/tentative
flags, so that exclusion is not asserted on Host. No Linux routing/netlink
manager or sysfs dependency is introduced.

Zephyr observes `net_if_get_default()` privately under its interface lock,
including native administrative/carrier flags and preferred IPv4 unicast entries.
That default-interface selection is composition policy. No public init/deinit,
up/down, address setter, DHCP control, gateway/mask query or subscriptions exist.

## Flood log

For a product that needs to see in its log that its network was flooded. `CONFIG_CRUX_NETIF_FLOOD_LOG`
(Zephyr only, off by default, experimental) writes one line when a flood of received frames starts and one
when it ends. **It only observes. It limits no frame, and it does not protect the device**: that is the
[receive limit](#receive-limit).

Once a second the system work queue reads the receive counters of the Ethernet interfaces through Zephyr's
[Ethernet statistics](https://docs.zephyrproject.org/latest/connectivity/networking/api/net_stats.html).

| Question | Answer |
| --- | --- |
| When does a flood start? | When an interface receives at least `CONFIG_CRUX_NETIF_FLOOD_FRAMES_PER_S` frames per second, as the mean between two readings. The product must set this value, well above its highest normal traffic; the build stops without it |
| When does it end? | When the rate has stayed below half of that value for 10 seconds. Floods with shorter pauses count as one |
| What do the lines say? | At the start: the interface, the rate and the limit. At the end: `seconds`, `frames` and `dropped` of this flood, and `floods` and `total_seconds` since the start of the device. No address and no frame content |
| Which frames count? | Every frame that the driver or Zephyr's Ethernet layer counts as received, as an error or as an unknown protocol. `dropped` is the errors, and includes a frame that Zephyr handled and refused, such as an ARP request for another device. **Frames that the controller drops because its receive ring is full are not included.** The real rate can therefore be higher, and a flood that the device cannot keep up with can stay below the limit and write no line |
| Does any counter have those frames? | At v4.5.0 the RT1180's driver reports the discarded frames of its port in `error_details.rx_missed_errors`. The flood log does not read it |
| Which drivers have the counters? | Not every one. At v4.5.0, `eth_nxp_imx_netc.c` (RT1180) has them. `eth_nxp_enet.c`, the RT1060's driver, has none: the log then says once that the interface is not watched |
| What about a switch (Zephyr DSA)? | **Its ports are not watched at v4.5.0.** The driver interface of the user ports (`dsa_eth_api`) has no counters, and the log says so once for each port that has a place. A frame that goes to a user port is not counted as received on the conduit, the interface between the processor and the switch. The conduit has no IPv4, so the flood log leaves it out without a line |
| How many interfaces? | Ethernet interfaces with IPv4, up to `CONFIG_NET_IF_MAX_IPV4_COUNT`, which is 1 by default and more with VLAN or loopback. The log names the first one that has no place, once |
| How much can it write? | Two lines for each flood. Short floods that repeat after the 10 quiet seconds write two lines about every 11 seconds for each interface, so a sender can push older lines out of the [log files](logging-contract.md#file-log) |
| What if the flood takes all the processor time? | The lines come late, or not at all if the watchdog resets the device first |
| Does a flood change the device state? | Not by itself. The network health follows the link and the address only |

The options `CONFIG_NET_STATISTICS_ETHERNET` and `CONFIG_NET_STATISTICS_USER_API` are needed.
The system work queue must stay cooperative (`CONFIG_SYSTEM_WORKQUEUE_PRIORITY` below 0, Zephyr's default is -1).
Otherwise application threads can delay the readings, and a short flood disappears in the mean of a longer time.

**Not known: the rate that a board withstands.** The scenario `tests/framework/network_flood` receives floods of
148,810 frames per second, the most that 100 Mbit/s carries, on `native_sim`. The processor time of a frame is an
input of that test, not a measurement. It checks that with 2 µs per frame in the driver the control thread keeps its
period and the network answers within a second after the flood, and that the control thread stops when the frames
need more time than the rate leaves. Which of the two a board shows needs a measurement on that board.

## Receive limit

For a product whose control must go on when its network is flooded. `CONFIG_CRUX_NETIF_RECEIVE_LIMIT` (Zephyr only,
off by default, experimental) keeps the threads above Zephyr's network receive thread running. The network may slow
down or stop during the flood, and comes back by itself. **No board has run it.**

By default Zephyr handles received frames on cooperative threads, which run before every application thread. Enough
frames then take all the processor time, and a watchdog resets the device. With the option:

1. The network receive thread is preemptible, at priority 13 by default (`CONFIG_NET_TC_RX_THREAD_BASE_PRIO`). It
   waits while a thread with a smaller number has work, and gives no packet back to the driver meanwhile.
2. The Ethernet driver soon finds no free packet. It then pauses, and the controller drops the frames.

| Question | Answer |
| --- | --- |
| Which threads go on? | Those with a priority number below the receive thread's: the application, the supervisor and the services of the framework, up to its reboot thread at 12, except while one of them waits for a thread below (see below). The HTTP server, Zephyr's network event thread, SSH and the log output (14) wait, and the file log (13) shares the time that is left. A flood of more than about a minute can therefore raise the framework's [alarm](framework/capabilities.md#alarm-without-a-reset) about SSH, which does not reset the device |
| How much time can a flood still take from them? | The driver reads at most `CONFIG_NET_PKT_RX_COUNT` frames at once, plus one frame for each port and pause. With `c` for the driver's time per frame, a thread on a device with one port starts at most (`CONFIG_NET_PKT_RX_COUNT` + 1) × `c` late, and then loses at most about `c` in each pause. `c` is not measured on any board. Only as an example, with 64 packets and an assumed `c` of 10 µs, the start is at most 0.65 ms late |
| How long is a pause? | One system tick in `eth_nxp_enet.c` (RT1060), and up to 20 ms in `eth_nxp_imx_netc.c` (RT1180), both at v4.5.0. With a short tick the RT1060 driver spends a noticeable share of processor time during the flood (by reading; not measured) |
| Which drivers does it need? | One that stops reading when no packet is free. The two above do. **Others were not checked, and the build does not refuse them** |
| What does it change without a flood? | A busy thread above the receive thread now delays the network, and one that never waits stops it. With the option, Zephyr's HTTP server and event thread run at 14, and its TCP work queue at 2, preemptible: above the application band (3 to 6), but below a thread at 0 or 1. Two or more transmit threads (`CONFIG_NET_TC_TX_COUNT`) need a higher `CONFIG_NET_TC_TX_THREAD_BASE_PRIO`; the build says which |
| Can the product choose the priority? | Yes, with `CONFIG_NET_TC_RX_THREAD_BASE_PRIO`. It must stay below every thread that has to go on. The build refuses a value that would stop a Crux service worker or the framework's reboot thread, and other settings with which the limit does not hold. It does not know the threads of the application |

**What it does not cover:**

- Frames that give their packet back at once or take none: a wrong checksum or length, or an interface that is
  administratively down. The drivers read these without a pause.
- A thread that waits for network data. It gets less data, or none.
- A thread that waits for a thread below the receive thread. With SSH, the framework's reboot thread does so in a
  factory reset: it waits for the SSH threads (14). If the flood lasts longer than its watchdog channel allows, the
  device resets, nothing is removed, and the reset counts towards safe mode. Repeat the factory reset after the flood.
- A thread that opens, connects or closes a socket. It can wait up to about 100 ms: Zephyr holds a lock while it waits
  for a free packet to copy a frame for a packet, raw or multicast socket (`NET_CONN_PACKET_CLONE_TIMEOUT`).
- TCP connections with unacknowledged data. They close after some seconds. Only the network comes back by itself; the
  application must reconnect.
- The time in interrupts.
- A connection or request flood within the received frames
  ([C18](framework/design/framework-platform-gaps.md#c18-request-rate-limit)).

The option excludes `CONFIG_NET_PKT_FILTER`. Zephyr's packet filter drops a frame on the driver's thread, which gives
the packet back at once, so the driver would not pause.

| Choice | Label | Source |
| --- | --- | --- |
| Stop the input while the queue behind it is full, and try again after a time | Standard practice | Mogul and Ramakrishnan, [Eliminating Receive Livelock in an Interrupt-Driven Kernel](https://www.usenix.org/legacy/publications/library/proceedings/sd96/mogul.html), section 6.6.1 |
| A preemptible receive thread with its own priority | Documented but optional | Zephyr v4.5.0, `subsys/net/ip/Kconfig`: `NET_TC_THREAD_PREEMPTIVE`, `NET_TC_THREAD_PRIO_CUSTOM` |
| Priority 13, and the refusals of the build | Project-specific | [Priority bands](framework/design/framework-spec.md#74-priority-bands-reference-configuration) of the framework |

The main alternative is a budget of frames for each round of the driver, as in
[Linux NAPI](https://docs.kernel.org/networking/napi.html). It needs a change of Zephyr's driver, and is not enough
alone: the RT1180's driver has a budget, but then yields only to threads of its own priority or above.

The scenario `network_flood.receive_limit` runs the floods above, and two that need more than all the processor time
for 5 seconds. It checks that the control thread keeps its period with 3 ms of work in every 10 ms, that the watchdog
does not reset the device, and that the network answers within a second after the flood. `native_sim` runs code in no
simulated time, so the times of a frame are inputs of the test here too. It shows neither the real driver nor the
cost of a frame, an interrupt or a thread switch.

## Configurations, assumptions and unsupported scope

Host/native real-stack tests bind peers explicitly to 127.0.0.1; primary status
also refers to loopback. Standard routing delivers that traffic locally. The
configured primary interface does not bind those sockets. The RT1060 build
uses the isolated integration probe health and network topology: static board 192.168.77.2/24, peer 192.168.77.1,
ports TCP 42420/UDP 42421, no gateway/DHCP/DNS required. Its overlay reserves
GPIO1.9 for PHY reset and uses the recorded local test MAC. The composition
reuses the existing generated MDIO completion correction without altering
upstream sources. Compilation does not establish physical traffic or safety to
operate the board. A new physical plan/approval is required before target use.

The Zephyr fixture must use embedded libc; native_sim's external Linux libc can
silently bypass Zephyr POSIX implementations. Its test-only Picolibc module is
pinned to the same Zephyr manifest revision, with source/provenance checks.
Required POSIX options enable additional native facilities (e.g. hostname,
socketpair, full libc, descriptor/poll/select tables); their existence does not
qualify those APIs for consumers. `CONFIG_CRUX_SOCKETS` requires the options rather
than recursively selecting a general POSIX profile. Broad `POSIX_API` and NET_TEST
are not required. Pinned Zephyr's unistd.h hides the existing `close` and
`gethostname` declarations behind broad POSIX_API. The Zephyr usage target
automatically injects a private, declaration-only header for standard `close(int)`
and `gethostname(char *, size_t)`, with C++ linkage protection, into C and C++
sources only; assembly sources of the consumer do not receive it. It publishes no
native include directory and implements no wrapper. The `gethostname` declaration
only removes a consumer's own declaration: hostname stays outside the qualified
profile, as stated above. `INADDR_NONE` is not declared; a consumer that needs this
non-POSIX macro defines it. Remove each declaration once the supported upstream
header exposes it for POSIX_DEVICE_IO or POSIX_NETWORKING; the native link map must
still resolve `close` to Zephyr device_io.c, not a libc stub.
Profile tests check actual Zephyr context allocation and return. Treat the
forced declaration as a pinned compatibility exception when reviewing native
dependency enforcement in Issue #24; it does not permit other private consumer
dependencies. Recheck the declaration, native symbol provider and C++ consumer
when upgrading Zephyr, and remove the injection when the narrow upstream header
configuration supplies it.

Native qualification uses six contexts/connections, 16 RX/TX packets and 64 RX/TX
buffers, with the configured 1500 ms TCP TIME_WAIT. Each sequential scenario
waits for zero contexts and fully restored pools (up to 500 ten-millisecond test
waits); the observed maximum settling time was 1520 ms. An initial unpaced run
exhausted contexts. Immediate reclamation, burst reconnect capacity and sustained
throughput are therefore unqualified. Holding six UDP sockets makes the next
native allocation fail with ENOENT; closing them permits fresh allocation. This
is a pinned-provider result, not a portable exhaustion errno guarantee. The
RT1060 build uses four contexts/connections, 16 RX/TX packets and 32 RX/TX buffers;
its runtime capacity and cleanup are not established by compilation.

Excluded: TCP servers, unconnected UDP, multicast/broadcast, DNS, IPv6, TLS,
raw sockets, arbitrary flags/options, multi-interface management, runtime address
changes, automatic recovery, comprehensive runtime compatibility, production
security and concurrent-load/long-run performance qualification. Physical link
loss, routing, MAC/PHY behaviour and target resource/timing results remain pending
unless identified physical evidence is separately accepted.

## Tuning and limits for products

This section is guidance. It restates the profile above and adds no option, function or
promise. Unless a row names v4.5.0, Zephyr citations are to v4.4.2, the `west.yml` revision when they were written, and were not
read again at the current pin v4.5.0. The same facts hold
in v4.4.0, where the `sockets_inet.c` lines are three lower, the `tcp.c` lines are one higher and
`Kconfig.tcp` is identical.

| Question | Answer | Source |
| --- | --- | --- |
| Which socket options does the profile cover? | One: `getsockopt(SOL_SOCKET, SO_ERROR)`, read once after a connect. `setsockopt` is not in the profile, and "arbitrary flags/options" are excluded | [Socket profile](#socket-profile) table (Connect outcome row), and the Excluded list at the end of the previous section |
| How long does a closed TCP socket hold its context? | After a normal close, the side that sends the first FIN waits in TIME_WAIT for `CONFIG_NET_TCP_TIME_WAIT_DELAY` milliseconds, default 1500. The context stays allocated meanwhile | `subsys/net/ip/Kconfig.tcp:44-47`; `subsys/net/ip/tcp.c:2647-2654` (the timer), `:3726-3751` (close sends FIN and enters FIN_WAIT_1), `:3611` (TIME_WAIT state). The contract's 1500 ms and its settling time are in the [previous section](#configurations-assumptions-and-unsupported-scope) |
| Can a product set that delay? | Yes, as a Kconfig value in the product's configuration, for example `CONFIG_NET_TCP_TIME_WAIT_DELAY=<milliseconds>`. Crux's Kconfig and CMake do not set it. Crux's qualification used 1500, so another value has no qualification evidence (a test configuration, `tests/native/isn_fail_closed/prj.conf:18`, sets 100 for its own purpose). Zephyr's help text names the trade-off: a long delay holds resources, a short one allows delayed packets to reach a reused port pair | `subsys/net/ip/Kconfig.tcp:44-60`; [Configurations](#configurations-assumptions-and-unsupported-scope) |
| What must `CONFIG_ZVFS_POLL_MAX` cover? | The poll events of the largest single `poll` call, because each call has its own array of that size. On a native socket, `POLLIN` takes one event and `POLLOUT` takes another on a TCP socket (none on a UDP socket). A negative descriptor takes none. When the events run out, `poll` returns -1 with `ENOMEM`. Other users share the setting: one thread polls the entries of all socket services and one eventfd in a single call, and stops with an error if that count is above the limit. The default is 3, higher with some features | v4.5.0: `lib/os/zvfs/Kconfig:77-84`; `lib/os/zvfs/zvfs_poll.c:26`, `:87-89`; `subsys/net/lib/sockets/sockets_inet.c:1809-1843`; `sockets_service.c:214-231`; `subsys/net/lib/sockets/Kconfig:79-90` |
| What must `CONFIG_NET_MAX_CONTEXTS` cover? | Every native context in use at once: one for each socket, a listener included, one for each incoming TCP connection from its SYN, accepted or not, and one for each closed TCP connection that the stack has not released. On the side that sends the first FIN, release comes after TIME_WAIT. With no free context, allocation fails with `-ENOENT`. The default is 6. A held TCP connection also keeps its `CONFIG_NET_MAX_CONN` entry, which this section does not size | v4.5.0: `subsys/net/ip/Kconfig:559-565`; `subsys/net/ip/net_context.c:546`; `subsys/net/ip/tcp.c:924`, `:969` (release), `:2196-2204`, `:2708`, `:2880-2887` |
| How long does it hold the context if the peer does not answer the close? | Until the retransmission limit, about 23 s with the default `CONFIG_NET_TCP_INIT_RETRANSMISSION_TIMEOUT` (200 ms), `CONFIG_NET_TCP_RETRY_COUNT` (9) and `CONFIG_NET_TCP_RANDOMIZED_RTO` (on, which adds half; without it about 15 s). A peer that acknowledges the FIN and keeps its own socket open has the same effect | v4.5.0: `subsys/net/ip/tcp.c:36`, `:4048-4049`, `:4950-4962` |
| Does `SO_LINGER` change how a socket closes? | At v4.5.0, yes, with `CONFIG_NET_CONTEXT_LINGER=y`. A linger time of 0 sends a reset instead of a FIN, drops unsent data and frees the context at once. A time of *n* seconds sends the data and a FIN, and a reset if the connection has not ended after *n* seconds; **`close` blocks for up to that time**, even on a non-blocking socket. Without the option, which is off by default, `setsockopt` returns 0 and has no effect, as always at v4.4.2 | v4.5.0: `subsys/net/ip/Kconfig:641-650`; `subsys/net/ip/tcp.c:3989-4049`; `subsys/net/ip/net_context.c:753-778`; `subsys/net/lib/sockets/sockets_inet.c:2906-2925` |
| What must `CONFIG_NET_RX_STACK_SIZE` cover? | The deepest call of the network receive thread. With `CONFIG_NET_TCP_ISN_RFC6528` that is the initial sequence number of the first incoming connection, made through PSA Crypto, which needs more than Zephyr's default of 1500 bytes, so Crux's module sets the default to 4096 with that option. A product that sets its own value checks it with `tests/zephyr/net_rx_stack` and leaves room for its own callbacks in that thread. An outgoing connect does the same work on the calling thread's stack, which this setting does not cover. Nor does it cover a packet that skips the receive queue: every packet with `CONFIG_NET_TC_RX_COUNT=0`, and those of the highest traffic class with `CONFIG_NET_TC_RX_SKIP_FOR_HIGH_PRIO=y` (off by default). Zephyr then processes the packet in the caller of `net_recv_data()`, on the stack of the network driver's receive thread, work queue or interrupt. A packet that the device sends to its own address then runs on the stack of the sender. Crux neither sizes nor tests those stacks | v4.5.0: `subsys/net/ip/Kconfig.stack:18-21`, `net_tc.c:53-54`, `net_core.c:536-553`, `net_private.h:222-230`; `zephyr/Kconfig` (`configdefault NET_RX_STACK_SIZE`); `tests/zephyr/net_rx_stack` |
| How is a TCP initial sequence number made? | With `CONFIG_NET_TCP_ISN_RFC6528`, Zephyr's default when `PSA_WANT_ALG_SHA_256` is set, from a keyed SHA-256 hash. Crux's module builds every such image with a `tcp.c` that refuses the connection when the key read or the hash fails: a RST to a SYN, and `-EIO` from a connect with no SYN. Without that option Zephyr uses `sys_rand32_get()`, which is not cryptographically secure, for every number | `subsys/net/ip/Kconfig.tcp` and `tcp.c` of v4.5.0; [patches/zephyr](../patches/zephyr/README.md#default-images-at-the-pin) |
| Is `SO_KEEPALIVE` available? | Only with `CONFIG_NET_TCP_KEEPALIVE=y`, which has no default and so is off, and only on a TCP socket. Otherwise `setsockopt` fails with ENOPROTOOPT. `TCP_KEEPIDLE`, `TCP_KEEPINTVL` and `TCP_KEEPCNT` need the same symbol; their defaults are 7200 s, 75 s and 9 probes | `Kconfig.tcp:171-200`; `sockets_inet.c:2597-2611`, `:2639-2654`, `:2945-2946` |

**Sizing the two limits.** Add the following for `CONFIG_NET_MAX_CONTEXTS`:

1. each listener;
2. the largest number of TCP connections and UDP sockets open at once, with those of every other user in the image;
3. the largest number of connections that the device closes first within any period as long as the TIME_WAIT delay plus the close handshake.

For `CONFIG_ZVFS_POLL_MAX`, add the events of the largest `poll` call.
If the image has socket services, also make it at least the number of their entries plus one.

Example: one listener, two TCP connections accepted from it, and one UDP socket.
The device closes at most two connections each second, evenly spaced, with the delay at 1500 ms and a close handshake shorter than 500 ms.
The context count is 1 + 3 + 4 = 8.
One thread polls the listener and the UDP socket for `POLLIN`, and both connections for `POLLIN` and `POLLOUT`, so the poll limit is at least 1 + 1 + 2 × 2 = 6.

This method is guidance drawn from the sources in the table, not an upstream formula.
A peer that does not answer a close holds the context longer, unless the socket has `SO_LINGER` as in the table.

**A product that needs keepalive or an abortive close** can get it from Zephyr's socket API, called directly in its own
adapter, with the Kconfig symbol in the table. The [SSH provider](ssh-wolf-provider.md#how-a-connection-closes) and the [web server](web-contract.md#how-a-timed-out-client-is-closed) use `SO_LINGER` for their own sockets.
Zephyr calls belong in adapters ([Choosing an API](choosing-an-api.md): Question 1; [route 1 of the
composition rules](composition-interfaces.md)), and the profile deliberately publishes standard
interfaces without wrapper functions (see [Boundary and composition](#boundary-and-composition)).
Crux has no wrapper for options and does not qualify those calls: the product owns their
tests, and the adapter's use of options outside this profile does not extend the profile.

**Not verified.** None of this was run. The citations are source reads of Zephyr, and the TIME_WAIT
behaviour on the wire, the effect of a changed delay on the RT1060 build and the `setsockopt`
declarations available to an adapter under the product's POSIX options were not tested. `SO_LINGER` is the exception on `native_sim`: `tests/framework/management_listener` covers the web server's timed closes, and `tests/zephyr/ssh_provider` has cases for the SSH provider, which are run by hand and not by CI (`scripts/test-ssh-provider.sh`).
The context count and poll limit of a real workload were not measured, and the poll events of TLS and offloaded sockets were not read.
