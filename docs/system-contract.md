# System contract

For product developers and component authors who use `<crux/system.h>` (`crux::system`):
the exact behaviour of service status, the watchdog, reset causes and the reset request.
System is Experimental and its physical acceptance is pending ([readiness](component-readiness.md),
[validation](system-validation.md)).

`components/system`, `<crux/system.h>`, `crux::system` own only these fixed lifecycle
mechanisms. Private Linux/Zephyr ports keep native declarations out of consumers.
This does not turn System into a container for unrelated future services.
The component uses only Base publicly: it has no registry, global health setter,
monitoring worker, automatic feeder or general OS abstraction.

## Design choice

System is a narrow Crux contract over native Zephyr facilities, with one watchdog activation
per boot (start, feed and status, no stop or reconfigure) and supervision owned by the application.
Watchdog and reset kept wholly native in the composition would give runtime logic no portable lifecycle, feed or reset operations.
Stop or restart, multi-channel callbacks and automatic supervision are not offered, because the pinned RT1060 driver cannot safely promise stop
and no independent multi-client or timer requirement justifies the machinery.

## Public surface

All calls return existing `crux_status_t`, with C17 declarations and C++17 linkage.
Reports and value tokens contain only ISO C/Crux values. The six operations are:

```c
typedef struct { uint32_t reserved; } crux_watchdog_t; /* zero invalid */
typedef enum {
    CRUX_WATCHDOG_UNAVAILABLE, CRUX_WATCHDOG_IDLE, CRUX_WATCHDOG_ACTIVE,
    CRUX_WATCHDOG_FAULTED, CRUX_WATCHDOG_EXPIRED
} crux_watchdog_state_t;

typedef struct {
    crux_status_t watchdog_status;
    crux_watchdog_state_t watchdog_state;
    bool watchdog_emulated;
    uint32_t watchdog_timeout_ms; /* zero before a successful start */
    crux_status_t reset_status;
    crux_status_t reset_cause_status;
} crux_system_status_t;

typedef struct {
    uint32_t supported;
    uint32_t causes;
} crux_reset_cause_t;

crux_status_t crux_system_status_get(crux_system_status_t *out);
crux_status_t crux_system_reset_cause_get(crux_reset_cause_t *out);
crux_status_t crux_system_reset_cause_clear(void);
crux_status_t crux_system_reset(void);
crux_status_t crux_watchdog_start(uint32_t timeout_ms, crux_watchdog_t *out);
crux_status_t crux_watchdog_feed(crux_watchdog_t watchdog);
```

Reset-cause flag names and values are component-owned, not native constants:

```c
enum {
    CRUX_RESET_CAUSE_POR         = 1u << 0,
    CRUX_RESET_CAUSE_PIN         = 1u << 1,
    CRUX_RESET_CAUSE_SOFTWARE    = 1u << 2,
    CRUX_RESET_CAUSE_WATCHDOG    = 1u << 3,
    CRUX_RESET_CAUSE_DEBUG       = 1u << 4,
    CRUX_RESET_CAUSE_CPU_LOCKUP  = 1u << 5,
    CRUX_RESET_CAUSE_HARDWARE    = 1u << 6,
    CRUX_RESET_CAUSE_SECURITY    = 1u << 7,
    CRUX_RESET_CAUSE_USER        = 1u << 8,
    CRUX_RESET_CAUSE_TEMPERATURE = 1u << 9,
    CRUX_RESET_CAUSE_OTHER       = 1u << 10
};
```

A provider need not support every flag; `supported` reports its current normalized
native supported-mask. OTHER means one or more native reasons outside the ten
named categories, including supported native categories not exposed individually.
Native constants/register values never escape. Multiple bits may coexist; zero
means no currently reported flag, not proof that no reset happened. Flags are
neither an ordered history nor a disambiguated initiating-event diagnosis.

## Status and readiness

`status_get` reports this component's fixed services: watchdog lifecycle/provider
availability, reset-request availability and reset-cause query availability. It
is not application readiness, fault assessment, recovery eligibility or a vote
on whether all required work is healthy. It does not inspect Time/network/Serial/
Logging progress or replace the existing periodic health/readiness helpers.

Return semantics are distinct from the contents of the report:

- Function OK means a complete report was produced. An unavailable/failing service
  is represented in its own field; it does not turn that field into OK. Null
  output is INVALID_ARGUMENT, unsupported context NOT_SUPPORTED and an inability
  to produce a coherent report IO. On a non-OK function return, output is unchanged.
- The report serializes component metadata and individual provider probes; it is
  not an atomic measurement of every peripheral at one instant. Later calls may
  observe different availability. No query starts/feeds a watchdog, clears causes,
  requests reset or authorizes cause-clear. Query may latch an observed watchdog
  fault or advance the Linux simulation's observed expiry state.

| Field | Exact meaning |
| --- | --- |
| `watchdog_status` | OK for an available IDLE/ACTIVE service; NOT_SUPPORTED for absent service, NOT_READY for a known unready device, IO with FAULTED, TIMEOUT with Linux EXPIRED |
| `watchdog_state` | Crux lifecycle/observed state, not proof that the application is making useful progress or a whole-system safety verdict |
| `watchdog_emulated` | Selected watchdog provider is a development/test simulation; not an autonomous hardware protection guarantee |
| `watchdog_timeout_ms` | Requested nominal timeout of the last successfully started watchdog; zero before success. A retained value in FAULTED does not prove current hardware timing/state |
| `reset_status` | OK if the selected reset-request mechanism is available; NOT_SUPPORTED if absent (including normal Linux). It does not promise successful completion or a reset duration |
| `reset_cause_status` | Result of supported-mask/read probing, without clearing: OK on available, valid observation; NOT_SUPPORTED when unimplemented, NOT_READY if known unready, IO on provider/validation failure. It does not establish that a diagnostic consumer received the initial cause |

`periodic_health_observe`, `periodic_health_joint_observe` and
`periodic_readiness` remain sample-owned. The application decides which
services/progress are required, when to report READY/DEGRADED, whether to arm/feed
or withhold feed, and what recovery action is justified. There is no platform
READY/HEALTHY setter, monitoring registry, automatic recovery or policy daemon.
A scenario that reuses the sample health policy keeps its 100 ms observation, 500 ms Time freshness,
16 s network freshness and 2 s watchdog timeout; those rules, recovery thresholds and
READY/DEGRADED decisions do not move into Crux.

## Watchdog lifecycle and ownership

### States

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> ACTIVE: start succeeds
    IDLE --> UNAVAILABLE: no or unready watchdog
    UNAVAILABLE --> IDLE: watchdog ready
    UNAVAILABLE --> FAULTED: native IO error
    IDLE --> FAULTED: native failure or unexpected running watchdog
    ACTIVE --> FAULTED: native loss or error
    ACTIVE --> EXPIRED: Linux simulation only
```

```c
crux_watchdog_t watchdog;

if (crux_watchdog_start(2000, &watchdog) == CRUX_OK) {
    /* The one supervisor feeds only after all required work has made progress. */
    (void)crux_watchdog_feed(watchdog);
}
```

One composition binds one exclusive watchdog. Only a successful `start` issues a
boot-local opaque token. Copying that value delegates feed access; it does not
create another watchdog, stop it, extend its lifetime or establish a security
boundary. The application owns one supervision policy and controls token sharing.
No dependency on Crux Thread and no fragile native thread-ID lifetime binding.

- Inputs must be validated before native effects. Null output is INVALID_ARGUMENT;
  zero timeout is OUT_OF_RANGE (it never means disabled or immediate expiry).
  Positive timeout bounds/resolution are provider-profile requirements, not
  universal platform limits. The `nxp,imx-wdog` provider profile accepts nominal
  500..64000 ms in exact 500 ms steps: outside range is OUT_OF_RANGE; unsupported
  resolution is NOT_SUPPORTED. Linux's initial emulated profile mirrors this for
  conformance. Other/future providers need their own documented profile; portable
  callers cannot assume that every provider accepts this range or step. No silent
  rounding/overflow or invented expiry/WCET guarantee. The initial scenario uses
  2000 ms; this is not product-derived production timing/sizing.
- The output is assigned only on success and is unchanged on every returned error.
  Its previous value is not read, so check the status before using newly supplied storage.
  Invalid inputs/unready device do not consume activation. Starting after a
  successful activation or a quarantined native activation attempt returns
  INVALID_STATE. Concurrent calls serialize; a later starter observes the
  completed first transition and cannot acquire a second owner.
- IDLE means Crux has not activated its qualified binding: the watchdog was
  observed unarmed, or the composition allows a hand-over and it runs already.
  An already running unowned native watchdog must not be silently adopted. The
  RT1060 port uses the native HAL running-status observation privately alongside
  the Zephyr API; unexpected pre-arming yields FAULTED/IO with no new owner.
- A composition whose bootloader starts the watchdog can allow the hand-over
  (`CONFIG_CRUX_SYSTEM_WATCHDOG_HAND_OVER`, off by default). `start` then sets the
  new time, feeds at once, because the i.MX WDOG loads a new time only at a feed,
  and reads the time back. It never stops the watchdog. The mode bits that are
  written once after a reset must be those that the port sets itself, except the
  pause for a debugger (WDBG). If they differ, `start` writes nothing, does not
  feed, and reports FAULTED/IO; the bootloader's time runs on and resets the
  device, unless the bootloader set it to pause in a low-power mode. The port
  cannot tell who started the watchdog, so the option is only for an image with
  no other owner.
  Either value of WDBG is accepted, because MCUboot's own setup calls
  `wdt_setup(device, 0)` and leaves it 0. That watchdog supervises a running image
  as Crux's own does, and refusing it only caused a restart loop. The bit keeps
  the bootloader's value: with 0 the watchdog runs on while a debugger stops the
  processor, and a stop longer than the time resets the device. Set
  `CONFIG_CRUX_BOOT_WATCHDOG` in MCUboot to have the pause. The other bits stay
  an error: they pause the watchdog in a low-power mode, drive its pin or raise
  an interrupt first, which changes the supervision itself. Linux's driver for
  this block (`drivers/watchdog/imx2_wdt.c`) goes further and takes a running
  watchdog over without comparing any of them.
  The hand-over is an option of the existing `start`, because the application has
  one start in either case and a second function would add a second owner path.
- An install/setup failure can leave native state installed or uncertain. Once
  native installation is attempted, unexpected failure quarantines that binding
  for the rest of the boot. No automatic disable, rollback, retry or rearm is
  promised. Report FAULTED; a watchdog may already be running despite the error.
- On success state is ACTIVE only after accepted native setup and a successful
  target running-status observation. Feed validates the issued token and active
  state, then calls the selected native feed operation. Invalid/zero token is
  INVALID_ARGUMENT. Known native loss/error yields IO/FAULTED. No fabricated
  hardware acknowledgement: native OK is the driver's accepted feed operation.
- EXPIRED is observable only in the Linux simulation; subsequent feed returns
  TIMEOUT, and restart remains invalid. On real hardware expiry can reset the
  processor before any status call; the API cannot promise an EXPIRED snapshot.
- No stop, destroy, release, runtime reconfiguration, multi-channel timeout,
  callback, public interrupt handler or ownership recovery operation. Loss of the
  application supervisor does not cancel the hardware watchdog. Tokens do not
  survive reboot and must not be persisted/replayed across boots.

The configured hardware timer is independent of normal task scheduling. The
application must arrange timely, progress-conditioned feeds with sufficient
margin for native calls, locks, logging and other work. No automatic feed on
query/error, no worker and no extension of freshness to obtain a passing test.

### Supervising several activities

System has one token per boot and no channels. A product that watches several
activities puts its own supervision in front of the one feed: one supervisor
thread holds the token and calls `crux_watchdog_feed()` only while every
required activity has made progress.

- **Zephyr's task watchdog.** Call `task_wdt_init(NULL)`, so that the task
  watchdog drives no hardware, give each activity a channel with
  `task_wdt_add()`, and let the activity call `task_wdt_feed()`. Give each
  channel a callback that only records the expiry, and let the supervisor stop
  feeding when it sees one, so that the hardware watchdog resets the device. The
  callback runs from a kernel timer in interrupt context, where System calls
  return NOT_SUPPORTED ([Concurrency, context and errors](#concurrency-context-and-errors)).
  A channel with no callback resets through `sys_reboot(SYS_REBOOT_COLD)`, which
  latches a software reset cause rather than a watchdog one.
- **The product's own supervisor.** Each activity reports progress, such as a
  counter, to the supervisor thread, which feeds only when every activity has
  advanced within its own period.

**`CONFIG_TASK_WDT_HW_FALLBACK` is forbidden.** The composition rejects every
statically selected second owner of the native watchdog, and this option is one
([Pinned native findings and qualified composition](#pinned-native-findings-and-qualified-composition)).
The System build stops with a configuration error when it is set
(`components/system/ports/zephyr/CMakeLists.txt`), whatever `task_wdt_init()`
is given. Its hardware timeout applies only when `task_wdt_init()` gets a
device: the task watchdog then installs the timeout and feeds the hardware
itself, beside System. Zephyr's default for it is `y`
(`subsys/task_wdt/Kconfig`), so a product that enables `CONFIG_TASK_WDT` sets
`CONFIG_TASK_WDT_HW_FALLBACK=n`.

## Reset causes: flags, initial observation and clear ownership

Cause query reads currently latched native reasons and the supported mask;
normalizes them to the Crux flags listed above; and returns both only after all
required reads/validation succeed. It never clears hardware. Supported means
what this provider can report, not a promise that one flag uniquely identifies
an initiating event. Known reasons preserve their distinct bits; unrepresented
native reasons map to OTHER rather than disappearing. Do not intersect causes
with the supported mask to silently discard evidence. If a native read reports cause bits outside its own advertised native supported
mask, return IO without publishing the report; do not erase that inconsistency by
masking or broadening `supported`. Unknown but natively advertised reasons may
still normalize to OTHER. A failed supported-mask query also returns its failure,
not a fabricated healthy/confirmed-missing value.

Multiple flags may accumulate across resets. Zero after a successful read means
no currently reported flags, not no prior reset. Persistence/clearability across
reset or power loss is native-specific. RT1060's combined SOFTWARE/CPU_LOCKUP
flags remain combined; the API does not disambiguate them or infer SOFTWARE/POR
when a provider cannot report it. No persistent boot journal or component-owned
copy of initial boot evidence is introduced.

| Outcome | Query/clear behaviour |
| --- | --- |
| Native mechanism unimplemented | NOT_SUPPORTED; no invented cause or successful no-op clear |
| Known device unready | NOT_READY |
| Failed native read/clear, invalid native report, failed verification or flags remaining after clear | IO |
| Failed query | Caller output unchanged; never opens clear permission |
| Clear before a successful explicit public query (provided service) | INVALID_STATE; no native clear call |
| Successful query with zero flags | OK with `causes=0`; caller may retain that observation |

**Initial boot diagnostic owner:** final application composition must designate
one boot/reset-diagnostic owner. In the reference scenario it is the bootstrap/
supervisor, which calls `reset_cause_get`, retains its returned report, and hands
copies to the intended diagnostic/runtime consumers before it elects to clear.
Required recipients and retention/delivery policy belong to that application.
Logging OK alone is not a delivery acknowledgement and cannot justify discarding
the only copy. Startup, status probing, watchdog start/feed and other components
must not auto-clear. Other consumers may make nondestructive reads; only the
composition's designated diagnostic owner may request clear. This is a declared
ownership contract, not an authentication system or a consumer registry.

A small internal ordering guard prevents accidental clear-before-observation:
only a successful explicit `reset_cause_get` allows a subsequent clear attempt.
`status_get` probes, failed reads and native probes do not count as consumption.
An admitted clear attempt consumes this permission even if the native operation
fails; another explicit successful query is needed before another attempt. The
application owner must still ensure that the intended consumers actually received
or retained their copy; the component cannot infer that from another thread's
read or from a Logging submission. No new public API/token is added for this guard.

Clear is explicit and destructive. It calls the native clear and verifies the
currently reported flags are zero before OK. It does not erase caller-owned
copies, verify undocumented latches or guarantee persistent-history deletion.
On partial/failed clear, the owner retains the earlier captured diagnostic
report and may query remaining flags; there is no automatic clear retry. Calls
are serialized, but unregistered direct native readers/clearers violate this
composition contract and cannot be made safe by a Crux watchdog token.

## Reset request: return and execution semantics

The public function returns `crux_status_t` because rejection/error paths return;
it must not be declared unconditionally noreturn. **It never returns CRUX_OK.**

| Provider/path | Execution and observable return |
| --- | --- |
| Zephyr rejection before dispatch | Detectable ISR/pre-kernel use returns NOT_SUPPORTED; absent mechanism NOT_SUPPORTED; known unready/pre-dispatch failure returns NOT_READY/IO where observable. No reset has been dispatched |
| Qualified Zephyr target dispatch | Release component metadata and enter native `sys_reboot(SYS_REBOOT_COLD)`. Normal success resets the processor and never returns to the caller; other tasks and in-flight operations may be terminated |
| Native target fails to reset after dispatch | Zephyr's noreturn implementation can idle forever after a failed architecture reset. The API cannot turn this into a returned IO or a bounded completion. Nonreturn alone is not evidence that a reset actually occurred |
| Normal Linux provider | Return NOT_SUPPORTED without rebooting the machine, exiting/restarting the application, inventing a boot epoch or changing reset-cause evidence. Linux emulates watchdog state/expiry, not successful machine reset |
| Controlled software test hook | A correctly nonreturning hook may record dispatch and terminate only a disposable test thread/process. This proves mapping/nonreturn forwarding, not a Linux/board reset or a new production simulation success contract |

The Cortex-M native path calls NVIC_SystemReset and ignores warm/cold distinctions;
SYS_REBOOT_COLD is the private initial mapping, not a public power-cycle guarantee.
Promise neither preserved RAM/peripheral state nor persistent reset provenance.
With Zephyr logging enabled, other than in minimal mode, the request calls `log_panic()`
before the reboot, so records that wait for the deferred logging thread are written out first.
The request does not join threads, flush storage, save Configuration, make busy
QSPI safe or implement recovery policy. The application prepares its safe state.
A real reset and its fresh-boot evidence need a separately approved physical
scenario; software dispatch/absence of return cannot substitute for that evidence.

## Concurrency, context and errors

Normal task context after startup only; detectable ISR/pre-kernel calls return
NOT_SUPPORTED. Status/get/clear/start/feed are privately serialized with native
mutexes, not a spin loop or a generic public lock API. A reset request releases
component metadata before entering a nonreturn native reset. State transitions
and tokens must remain coherent under overlap. No whole-call latency/fairness or
IRQ-off/WCET claim. Caller-owned output storage must not race other writers.

Native errors remain private. Retain supported-vs-unready-vs-fault distinctions.
No native access after a failed validation; no successful publication of partial
reports; no silent adoption or cleanup of uncertain irreversible hardware state.

## Pinned native findings and qualified composition

Inspected native revisions: Zephyr `684c9e8f32e4373a21098559f748f06915f950c9`,
NXP HAL module `2c2f28ac333e995d7279777409817c4b4f92c1ec`. The Zephyr
`modules/hal_nxp/mcux/mcux-sdk-ng/drivers/drivers.cmake` selects `driver.wdog01`
for `CONFIG_WDT_MCUX_IMX_WDOG`.
The findings below were inspected at Zephyr 4.4.0; they are not checked at the 4.5.0 that `west.yml` pins.

- Zephyr 4.4.0 `wdt_mcux_imx_wdog.c` maps `nxp,imx-wdog` to the SDK **wdog01** HAL,
  not the unrelated generic `drivers/wdog` implementation. `WDOG_Deinit` documents
  WDE as write-once and may do nothing while Zephyr disable still returns 0.
- Zephyr encodes timeout as `((ms*2)/1000)-1`, accepts no positive minimum window,
  and stores the value before a `>128` check. The advertised 0.5..128 s comment does
  not describe that actual acceptance boundary. The conservative subset
 500..64000 ms in 500 ms steps avoids silent rounding/overflow/unsupported values.
  No upstream patch or full-range production claim is made.
- `hwinfo_mcux_src.c` maps RT1060 LOCKUP_SYSRESETREQ to both CPU_LOCKUP and
  SOFTWARE; supported masks have feature-conditioned definitions. Preserve the
  returned combinations and OTHER rather than claiming one exact initiating cause.
- The watchdog is the enabled `nxp,imx-wdog` node that the devicetree selects with
  `crux-watchdog0`, on any board; the native HWINFO, REBOOT and WATCHDOG facilities are required.
  Missing or wrong resources are rejected. Accepted is not qualified: how the watchdog reset is
  wired on a board is not checked. `mimxrt1060_evk@B//qspi` is the reference target. Exclusive ownership must be enforced before
  any token is issued: `CRUX_SYSTEM` together with `CONFIG_CRUX_INTEGRATION_PROBE`
  (including its integrated variant) fails configuration, even if integration probe test commands
  are off. That image owns native arm/feed and unconditionally reads/clears
  reset cause at boot; the token cannot arbitrate or protect against those calls.
  Also reject WDT Shell, HWINFO Shell clear access and Task-WDT hardware fallback
  in this initial composition. Existing integration probe images remain unchanged and separate.
  A HAL pre-armed observation is an extra runtime check, not a substitute for
  rejecting two statically selected owners. Unknown direct native clients remain
  outside this exclusive ownership contract; no generic reservation system added.
- Start uses minimum 0, requested nominal maximum, RESET_SOC, no callback; retain
  the reviewed pause-when-debug-halted option and no sleep-pause promise. Debug,
  low-power modes, oscillator/tick behaviour and exact reset consequences remain
  target-specific/physically unverified. No power-management policy added.
- Linux is an explicitly emulated development provider, using monotonic time and
  lazy deterministic expiry observation on get/feed; it never resets the host and
  does not claim an autonomous hardware guard. Reset request and reset-cause
  get/clear are NOT_SUPPORTED in its normal profile. Private test controls inject
  time/faults outside public headers, without pretending a machine reset occurred.
- native_sim uses the real Zephyr kernel/device watchdog dispatch with a controlled
  fixture device and controlled reset/fault hooks where needed. Reuse the pinned
  native_sim HWINFO get/clear implementation for its positive synthetic POR/
  SOFTWARE path; those flags are simulator evidence, not physical reset evidence.
  Never call an actual machine reset. Nonreturn reset mapping can be checked in a
  disposable test thread with a correctly nonreturning native hook; do not wrap a
  noreturn function with an ordinary returning fake (undefined compiler behaviour).

## Limits

- System is not a production safety function. Watchdog endurance, persistent reset provenance
  and worst-case scheduling are not qualified.
- Software tests are not physical watchdog or reset acceptance ([validation](system-validation.md)).
- The normal target bootstrap of the consumer example never automatically arms the watchdog or requests a reset.
