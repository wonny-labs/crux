# Network settings service: validation record

Status: dated record. The work and runs below date from November and December 2026. This page was assembled on 2027-01-01.

Reader: someone who checks how the network settings service was delivered or what a run found.
It keeps the sections and passages that were cut or condensed from the page below, as written, with links adjusted.
It is not the home of current rules: those are on the linked page.

## From [`network-settings-service.md`](network-settings-service.md)

### Opening text

Status: Host results, and the routes run over HTTPS on `native_sim` in [the services image](native-management-services.md) with a no-op apply port. The optional Zephyr apply port has a `native_sim` loopback suite. The framework composes the service with that port, and its scenario `tests/framework/network_settings` covers a change, a restart and a recovery on the loopback interface ([behaviour](framework/capabilities.md#network-address)). Nothing here has run on a board, and nothing has applied an address to a physical interface. Host and `native_sim` results are interim
results, and physical evidence stays tracked apart. Decisions W5 to W8 and W14 of [the frontend foundation
design](plans/web-frontend-foundation-design.md#network-settings) and [the owner's approval on #183](https://github.com/wonny-labs/crux/issues/183#issuecomment-6637976084)
are the basis. [DHCP](network-settings-service.md#dhcp) replaces W8 and narrows W7.

Owner: `components/network_settings`. Public header `<crux/network_settings.h>`, usage target `crux::network_settings`.
The routes are in `components/web/management/web_management_network.c` and are described in
[`web/api/openapi.yaml`](../web/api/openapi.yaml). The commands `network show`, `network set` and `network recover` are `<crux/network_settings_cli.h>`.

### What is built, faked and untested

| Part | State | Evidence |
| --- | --- | --- |
| The checks of the specification, the address text and the check key | **Built** | Host, with vectors shared with the TypeScript client, an oracle, and 250,000 random pairs of sets |
| Boot: load, decide, apply through the product's port, fall back | **Built** | Host, on the real Configuration mechanism and the fake provider |
| The service: state, request, save in four phases, recovery, events | **Built** | Host, on the real Access core and the real Configuration service |
| A save cut by a power loss between any two writes | **Built as a test**, with the fake provider | Host: 4 starting states, 7 cut points, 2 ways of cutting |
| Another session's `config.save` landing in the middle of a set, or right after a failed phase | **Built as a test** | Host, through a wrapped `try_update` |
| `GET` and `PUT /api/v1/network` | **Built** | Host, on the real Web core, session module and services |
| A bounded reader of the `PUT` body | **Built** | Host, with generated and mutated input |
| The routes' answers against the specification | **Built** | `Web.network_openapi`: real answers, with negative controls |
| Serial recovery command `network recover` | **Built** | Host, on the real registry and the scripted access control of the command line suites |
| Commands `network show` and `network set`, on serial and SSH | **Built** | Host, the same way |
| The mock and the TypeScript client | **Changed, small** | Node.js unit tests, including the shared vectors |
| Apply port: Host fake, and a no-op provider for a composition that applies nothing | **Built** | The fake is used by every other suite. The no-op is linked by `tests/network_settings/no_apply.c`, which shows that its boot report reads not applied. |
| Apply port on Zephyr, over `net_if`, selected by `CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR` | **Built, optional** | A `native_sim` suite on the loopback interface (`tests/network_settings/zephyr`). The framework selects it with `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS`. |
| DHCP as a choice, selected by `CONFIG_CRUX_NETWORK_SETTINGS_DHCP` | **Built, optional** | Host with a fake port, and Zephyr's client on `native_sim` with a small server in the test (`tests/framework/network_dhcp`). No real server and no board. |
| A second interface, selected by `CONFIG_CRUX_NETWORK_SETTINGS_SECOND` | **Built, optional** | Host with fake ports, and Zephyr's IPv4 code and DHCP client on two dummy interfaces of `native_sim` (`tests/framework/network_second`). No board. |
| A composition that serves the routes, links the service or owns the table | **Not in #213.** [The services image](native-management-services.md) of #242 does, with a no-op apply port, and so does the framework, without the routes and with the Zephyr port. | `native_sim` |
| `native_sim` | **Not run by #213.** Run later in [the services image](native-management-services.md): the read, and a change that answers `501 not_supported` because nothing can be saved. | `native_sim` |
| RT1060 compile | **Built by hand** in `tests/board_images/network_settings`; CI does not build it | |
| Saving on the target | Only with the Settings File provider: [Saving on the target](network-settings-service.md#saving-on-the-target) | |
| Applying saved values on RT1060-EVKB | **Not run.** It needs separately approved physical evidence. | |

### Tests

`scripts/test-network-settings.sh` runs these under the debug and sanitizer presets, with clang-tidy and the interface policy.
`scripts/test-web.sh host` runs the `Web.network_*` ones, and the root host build runs all of them.

| Suite | Cases | Covers |
| --- | --- | --- |
| `NetworkSettings.validation` | 8 | Every line of the shared vectors, the address text and its formatter, each rule at each edge, 200,000 random settings against an oracle written as arithmetic, 100,000 random strings, and every mix of 80 sets and of 250,000 random pairs against the check key, whose value for two sets is fixed |
| `NetworkSettings.boot` | 7 | Every row of the decision, a first boot, saved values, each fault, a refused apply, bad arguments |
| `NetworkSettings.service` | 23 | Not ready, start, both permissions with every kind of session, the state, validation, the save and its write order, each of six failed writes, a refused write, an ended session, other marks, recovery |
| `NetworkSettings.power_loss` | 92 | The table above, again with the table in the opposite order, one failed write on a store that then works, with and without its record stored, a failed flag on a recovered store in both table orders, a failed save at each write followed by the recovery cut after any write, a failed save at each write followed by another session's `config.save`, the check key written before and after the values whatever the table's order, a cut after each write between two sets whose mixture has the old check key, a torn record in each key at each length, and the 14 mixes of two stored sets |
| `NetworkSettings.foreign_save` | 32 | A foreign `config.save` after each update, with and without a cut; one at each step between a failed check key or flag and the zero check key; a refused update of the zero, the new key and the flag; no save, no retry and no recovery that writes while the zero cannot be updated; another session's mark saved with the zero |
| `NetworkSettings.busy` | 3 | A short hold waited out, a long hold failing the save with nothing half done, and a server thread that never waits |
| `NetworkSettings.progress` | 4 | On a Zephyr-like build, the worker's progress reports during a wait and before each of its four saves, and none from another thread that saves |
| `NetworkSettings.concurrency` | 1 | Three requesters, two readers and the worker, with consistent states and one event for each accepted request |
| `NetworkSettings.lock_faults` | 2 | The state's lock, and the worker's lock, failing to come in time |
| `NetworkSettings.dhcp` | 14 | The choice of DHCP with a fake port: save, load, permission, a client that does not start, the lease, `reboot_required`, `recover`, and each write of a change in both directions failed and cut |
| `NetworkSettings.cli_dhcp` | 4 | `network set dhcp` and each `lease:` line of `network show` |
| `NetworkSettings.no_provider` | 1 | The target's behaviour above |
| `NetworkSettings.no_apply` | 2 | The no-op apply port: saved values and the defaults both read not applied, with `source` default, and `GET` shows the saved set and no running values |
| `NetworkSettings.cli` | 17 | The table through the real registry. `network recover`: serial and not SSH, hidden without the permission, a failed save, a save in progress. `network show` and `network set`: both channels, each permission, the five lines, no running address, a set that saves for the next boot and applies nothing now, a remote session that goes on after a set, each rule's refusal with the names of `PUT`, 13 malformed lines, a busy service and a failed save |
| `crux.network_settings.apply_zephyr` | 8 | `native_sim`, `scripts/test-network-settings-native.sh`: the Zephyr apply port on the loopback interface. The defaults replace the image's address; the saved set replaces the defaults, as the boot after a set does; a repeated apply; a saved link-local address read back and replaced; a failed add and a netmask set elsewhere, each leaving no address and no gateway, then the fallback, after a netmask failure also while the old address is held; no address, no running values; refused arguments |
| `crux.framework.native_sim.network_dhcp` | 11 | `native_sim`: the DHCP port with Zephyr's client and a small server in the test. A lease, no server, a late server, renewal, the end of a lease, a changed address, also while a connection holds the old one, link down and up, a lease with no end, a static address that ends the client, and a stop that leaves a static address |
| `crux.framework.native_sim.network_settings.dhcp` | 1, with 3 boots | `native_sim`: a framework image that changes to DHCP, starts without a server, serves HTTPS on an address that comes later, and recovers |
| `crux.framework.native_sim.network_settings.no_storage` | 1 | `native_sim`: a framework image with DHCP whose credential store cannot start. The default address stays, although a server answers. |
| `Web.network_routes` | 18 | Both routes for success, no session, no permission, the forgery checks, each rule, 39 malformed bodies, content type, size, methods, one save at a time, a failed save, the closed connection, an ended session |
| `Web.network_short_reads` | 1 | The same bodies, with the core handing them over 1, 2, 3, 7, 16, 255 and 256 bytes at a time through a wrapped `crux_web_read_body`, and the same answers |
| `ManagementProviders.events` | | Now also the real event provider of this service: the three identifiers, their results, the user and channel of the session, no subject, and an ended session |
| `Web.network_fuzz` | 4 | 20,000 generated bodies with every cut, 60,000 mutated bodies, 40,000 random byte strings, and 3,000 bodies through the route |
| `Web.network_no_provider` | 1 | The `501` |
| `Web.network_openapi` | 1 | 27 real answers against the merged specification, with 17 negative controls |
| Node.js | | The shared vectors, the client's gateway class rule, and the mock's order of answers, within `npm run test:unit` |

The fuzz is deterministic: every stream has a fixed seed. For each body it checks that an accepted body re-encodes to one that reads
the same, that every cut of a body is refused, that text after the object is refused, and that through the route nothing is
written without a `202`.

### Mutations

Each was applied alone to the committed source, the suites above were built and run, and the source was restored. A mutation that
no test fails on is listed with its reason.

| Mutation | Caught by |
| --- | --- |
| the decision ignores the check key | `NetworkSettings.boot`, `NetworkSettings.power_loss` |
| the check key ignores the gateway | `NetworkSettings.validation` |
| the check key ignores the prefix length | `NetworkSettings.boot`, `NetworkSettings.power_loss`, `NetworkSettings.validation` |
| the check key ignores the address | `NetworkSettings.validation` |
| the flag is saved first | `NetworkSettings.power_loss`, `NetworkSettings.service` |
| the check key is saved with the values and the flag with it | `NetworkSettings.busy`, `NetworkSettings.concurrency`, `NetworkSettings.foreign_save`, `NetworkSettings.lock_faults`, `NetworkSettings.power_loss`, `NetworkSettings.service`, `Web.network_fuzz`, `Web.network_openapi`, `Web.network_routes` |
| the check key is never saved | `NetworkSettings.busy`, `NetworkSettings.concurrency`, `NetworkSettings.foreign_save`, `NetworkSettings.lock_faults`, `NetworkSettings.power_loss`, `NetworkSettings.service`, `Web.network_fuzz`, `Web.network_openapi`, `Web.network_routes` |
| the flag is never set true | `NetworkSettings.busy`, `NetworkSettings.concurrency`, `NetworkSettings.foreign_save`, `NetworkSettings.lock_faults`, `NetworkSettings.power_loss`, `NetworkSettings.service`, `Web.network_fuzz`, `Web.network_routes` |
| recovery saves the flag as true | `NetworkSettings.cli`, `NetworkSettings.service` |
| the decision ignores the flag | `NetworkSettings.boot`, `NetworkSettings.power_loss`, `NetworkSettings.service` |
| a request needs no permission | `NetworkSettings.no_provider`, `NetworkSettings.service` |
| GET needs no permission | `NetworkSettings.service` |
| GET checks write and not read | `NetworkSettings.service`, `Web.network_routes` |
| recovery needs no permission | `NetworkSettings.no_provider`, `NetworkSettings.service` |
| the broadcast address is accepted | `NetworkSettings.validation`, `Web.network_routes` |
| the network address is accepted | `NetworkSettings.validation`, `Web.network_routes` |
| a gateway equal to the address is accepted | `NetworkSettings.boot`, `NetworkSettings.validation`, `Web.network_routes` |
| a gateway of 0.0.0.0 is accepted | Equivalent: 0.0.0.0 is also refused by the class rule, which every gateway meets |
| the gateway may be a subnet's broadcast address | `NetworkSettings.validation`, `Web.network_routes` |
| the gateway may be outside the subnet | `NetworkSettings.validation`, `Web.network_openapi`, `Web.network_routes` |
| a gateway of loopback class is accepted | `NetworkSettings.validation` |
| a prefix length of 31 is usable | `NetworkSettings.validation`, `Web.network_openapi`, `Web.network_routes` |
| a prefix length of 0 is usable | `NetworkSettings.validation`, `Web.network_routes` |
| multicast is unicast | `NetworkSettings.boot`, `NetworkSettings.service`, `NetworkSettings.validation`, `Web.network_no_provider`, `Web.network_openapi`, `Web.network_routes` |
| an address may have a leading zero | `NetworkSettings.validation`, `Web.network_routes` |
| an address may have four digits in an octet | Equivalent: a fourth digit is refused by the range check and by the leading-zero rule |
| a failed save keeps the stored set shown as saved | `NetworkSettings.power_loss` |
| a failed save is reported as saved | `NetworkSettings.busy`, `NetworkSettings.foreign_save`, `NetworkSettings.power_loss`, `NetworkSettings.service`, `Web.network_openapi`, `Web.network_routes` |
| a save that finds the Configuration service busy does not wait | `NetworkSettings.busy`, `NetworkSettings.concurrency` |
| a second request is queued over a running one | `NetworkSettings.busy`, `NetworkSettings.concurrency`, `NetworkSettings.service`, `Web.network_openapi`, `Web.network_routes` |
| a recovery runs beside a save | `NetworkSettings.cli`, `NetworkSettings.service` |
| the boot does not fall back when the port refuses the saved values | `NetworkSettings.boot` |
| a save with no provider is queued | `NetworkSettings.no_provider`, `Web.network_no_provider`, `Web.network_openapi` |
| reboot_required is always true | `NetworkSettings.no_provider`, `NetworkSettings.service`, `Web.network_no_provider`, `Web.network_openapi`, `Web.network_routes` |
| the saved set is hidden when the flag is false but shown | `NetworkSettings.service` |
| a successful save records no change | `NetworkSettings.concurrency`, `NetworkSettings.power_loss`, `NetworkSettings.service`, `Web.network_routes` |
| a failed save records no event | `NetworkSettings.busy`, `NetworkSettings.power_loss`, `NetworkSettings.service`, `Web.network_routes` |
| the web PUT leaves the connection open | `Web.network_fuzz`, `Web.network_routes` |
| the web PUT accepts any content type | `Web.network_routes` |
| no provider is a 503 | `Web.network_no_provider`, `Web.network_openapi` |
| busy is a 409 body | `Web.network_openapi`, `Web.network_routes` |
| the PUT route is for network.read | `Web.network_routes` |
| the GET route is for network.write | `Web.network_routes` |
| the saved set is shown to GET when there is none | `Web.network_no_provider`, `Web.network_openapi`, `Web.network_routes` |
| a failed save is shown as pending | `Web.network_openapi`, `Web.network_routes` |
| a refused value reports no field | `Web.network_fuzz`, `Web.network_no_provider`, `Web.network_openapi`, `Web.network_routes` |
| the reader accepts a repeated member | `Web.network_routes` |
| the reader accepts another member | `Web.network_routes` |
| the reader accepts text after the object | `Web.network_fuzz`, `Web.network_routes` |
| the reader accepts a missing prefix length | `Web.network_routes` |
| the reader accepts a fraction | Equivalent: the character after a fraction or exponent is refused by the object's own grammar, so this is a second line of defence |
| the reader accepts a leading zero in the prefix length | `Web.network_routes` |
| the reader accepts a NUL in a key | `Web.network_routes` |
| a negative prefix length reads as a large one | Equivalent: both values are not usable, and both give the same `prefix_not_usable` |
| the new check key is saved with the values, with a reversed table | `NetworkSettings.power_loss` |
| a failed save leaves its check key marked | `NetworkSettings.power_loss` |
| the body of the `PUT` is read once | `Web.network_short_reads` |
| the real event provider maps a change to a failure | `ManagementProviders.events`, `Web.network_fuzz`, `Web.network_openapi` |
| the real event provider drops the user | `ManagementProviders.events` |
| the real event provider swaps two identifiers | `ManagementProviders.events` |

60 mutations: 56 caught, and 4 equivalent. The last six were added with the review's findings. Mutations of the Web core, the session module and the Configuration service were not tried: they belong to earlier changes.

### Results

Local runs in container `crux-213`, image `crux-pilot-devcontainer:local` under amd64 emulation, at the revision of the pull request. CI results are in the pull request.

| Check | Level | Result |
| --- | --- | --- |
| `NetworkSettings.*`, 10 suites with 144 cases, `Web.network_*`, 5 suites, and `ManagementProviders.events`, debug preset, clang 18 | Host | Pass |
| The same CTest entries on GCC 13 with `-fsanitize=address,undefined -fno-omit-frame-pointer -Wno-format-truncation` | Host, sanitizer | Pass. The local clang has no sanitizer runtime, so `host-sanitize` itself was **not** run locally, and CI's host workflow runs it. |
| The whole host build and `ctest`, 294 tests of which 15 are the network settings suites | Host | Pass, with the new suites included |
| clang-tidy 18 on the component, the web sources and every new suite | Host | No finding after six fixes |
| `clang-format` 18 on every changed C and C++ file | Host | Clean |
| `check-native-interfaces.py`, `check-web-routes.py`, `check-web-boundary.py`, `check-mgmt-services-boundary.py`, `check-cli-boundary.py` | Host | Pass |
| `scripts/check-management-api.sh` (Spectral 6.16.3, Node.js 24.22.2) and `python3 -m unittest discover -s tests/management_api` | Node.js | Pass |
| `npm run check:types`, `typecheck`, `check:pins`, `check:dom`, and the unit tests of the client, the mock, the type generator and the build tools (556 tests), regenerated types | Node.js | Pass. Run in the container, on a copy of `web/` and `.github/` in its own file system. |
| `node --test tools/test/boundary.test.ts` in `web/`, on the repository itself | Node.js | Pass, 43 of 43. The shared vectors moved out of `web/api` for it: [decision 22](#decisions-taken-without-an-answer). |
| First run of the service suites against a stub of every function | Host, red | boot 6 of 6 cases failed, service 21 of 21, power loss 50 of 50, foreign save 20 of 20, no provider 1 of 1, concurrency 1 of 1. After the review, the recovery cut and the foreign save after a failed save failed on the code without the zero check key (the failed key 3 in each), and passed with it. Validation crashed the stub and busy hung it, so neither printed a total. The web, fuzz and command line suites were written after the code they test, and the mutations above are their check. |
| 54 mutations | Host | 50 caught, 4 equivalent, as above |
| `native_sim`, RT1060 compile, `host-sanitize` with clang, a browser against the routes, any board | | **Not run** |

### Decisions taken without an answer

| # | Decision | Narrower choice | Alternative |
| --- | --- | --- | --- |
| 1 | The check key is a 32-bit mix of a tag and the three values | It needs no table or library, and the suites hold it against every mix of 80 sets and 250,000 random pairs | A CRC, or a longer key over a second record |
| 2 | A save is four phases, each its own `save_local`, whatever the table's order. The first stores a check key of zero. | The ordering guarantee must not depend on a composition copying five entries in the right order. Without the zero, a mixture that has the old set's 32-bit key would boot. | One `save_local` over a table in order, which `crux_network_settings_entries()` also provides. A longer key makes a collision rarer and does not exclude it. |
| 3 | The parameters sit in the Configuration service's table under `network.private` and are saved with `save_local` | The service's own document names this, and a second user of the provider would break its serialisation | A private provider call, which the service forbids after start |
| 4 | `use_saved` defaults to false, and a missing flag with other records is `INCOMPLETE` | An empty or half-written store must not apply anything | Default true |
| 5 | A malformed address is `400` `bad_request`, and a prefix length that is a plain integer of any sign or size is `prefix_not_usable` | The mock did the same, and the specification has no field code for malformed text | A field code for malformed addresses, which is a specification change |
| 6 | Every refusal of a gateway is `gateway_outside_subnet`, and a gateway of non-unicast class is refused | The specification has one code, and the mock already did this. The class rule closes a gap that a small prefix length opens. | A new code, which changes the specification and the generated types |
| 7 | 169.254.0.0/16 is accepted | The client accepted it, and the issue lists the checks | Refuse link-local |
| 8 | After a failed save, no saved set is shown, and once the new key was used, the check key is updated to zero and stored, with the flag as false if the save had set it | The stored bytes may have changed, and the specification's example agrees. The zero stops a later save or an interrupted recovery from completing the failed set. The stored zero also covers a new key that is already in the store, which no lock or discarded mark could undo. | Re-read the store, which the Configuration service does not offer after start; hold its lock across the phases, or discard the failed mark, each of which needs a new public function |
| 9 | `network.changed` is recorded when the save ends, not when the request is accepted | The contract names a change, and an accepted request that never saves is not one. Every accepted request ends in one event. | Record at acceptance as well |
| 10 | No event at boot | There is no session, and no identifier names it | A new identifier, which is a change to the contract's table |
| 11 | The service owns its worker thread, and `crux_network_settings_work_once()` is public | The command line and a Host test can use the same step | The web module owns the worker, as for the configuration save |
| 12 | No provider is detected from the boot's loads, and answers `501` after the rules | No flag for a composition to get wrong, and the mock's order made the same | A setting |
| 13 | The mock's `501` moved after the rules and before `busy` | The device decides in that order, and the specification now says so | Change the device to answer `501` first |
| 14 | `PUT` closes the connection after every answer | The convention of the other management updates | Close only after a refusal |
| 15 | The content-type check and the body read loop are repeated in the network source | #187's file stays unchanged | Move them to a shared file |
| 16 | The network routes are separate sources, so a composition without them compiles none of this | They need `crux::network_settings`, which the other routes do not | Add them to the existing list |
| 17 | The Zephyr apply port is optional, behind its own symbol, with a test on the `native_sim` loopback interface | A product may still write its own port, and the image that shows it needs no Access and no network peer | Make it the module's default port, or test it in a management image, whose sockets are offloaded to the host |
| 18 | `scripts/test-web.sh` gains the targets and the tidy path of the new suites, and `scripts/test-network-settings.sh` is new | A protected path, edited only to add targets and a source directory, as the test runner of a component added in the same work. No suite, board, option or warning flag is removed. | Leave the suites to the full host preset alone |
| 19 | `tests/configuration/fault_provider.c` gains a log of the written keys | Additive, and the only way to see the order of the writes | A provider of its own |
| 20 | The top-level `CMakeLists.txt` gains the option `CRUX_BUILD_NETWORK_SETTINGS`, on by default as the other components are | The component list | None |
| 21 | The web network sources include `web_management_internal.h`, which includes the status header | The writer functions are there, and `crux_mgmt_status_api` is headers only | Split the writer out |
| 22 | The shared validation vectors are in `tests/network_settings/validation-vectors.tsv`, and the client's Node.js test reads them there | A C build may name `web/api/openapi.yaml` and no other file of `web/api`, and the rule is `web/tools/c-boundary.ts`. A frontend test reading a firmware test-data file breaks no rule. | Extend the rule to this one file, which is the owner's decision to take |

### Acceptance criteria

| Criterion of #213 | Where |
| --- | --- |
| The service decides and specifies the checks of the client | [Rules](network-settings-service.md#rules), the vectors, `NetworkSettings.validation`, and the vectors test in Node.js |
| Host cases: permission, invalid values, save failure, a mixed set after an interrupted save, fallback, recovery | `NetworkSettings.service`, `.power_loss`, `.foreign_save`, `.boot`, `.cli`, and the web suites |
| The limits are declared | [Limits](network-settings-service.md#limits) |
| `crux_netif` read-only, no native type in the public header | Unchanged, and `check-native-interfaces.py` |
| Saving on the target, and what a composition without a provider does | [Saving on the target](network-settings-service.md#saving-on-the-target) |
| Applying saved values on RT1060-EVKB shown with separately approved physical evidence | **Not met here.** No hardware was operated. |

### What is not verified

- Conflict detection with the Zephyr port, and an address held by a connection at the moment of a boot.
- DHCP with a real server, on a physical interface or on a network with more than one server.
- Two failure paths of the Zephyr port: no default interface, and a clean-up removal that itself fails after a netmask
  failure. Neither can be produced with real Zephyr state on `native_sim`.
- The port on a physical interface, and a board.
- The worker's stack and time, the handlers' time on the server thread, and how long a save takes on a target.
- Safari, and a browser against the real routes: the Preact screen was not run against them.
- A power loss on a real Configuration provider. Every power loss here is the fake provider's.
- `host-sanitize` with clang: the local clang has no sanitizer runtime, so the local sanitizer run is on GCC.
- The commands over SSH in a Zephyr image.

### Passages condensed on the page

#### Rules

One definition, `crux_network_settings_validate()`, decides. The web routes, the command line and the boot all call it, and
`tests/network_settings/validation-vectors.tsv` holds the TypeScript client to the same lines.

| Rule or effect | Finding or place | Notes |
| --- | --- | --- |
| The text of an address is four decimal octets of 0 to 255, no leading zero, no sign, no space | `400` `bad_request` | The reader refuses the body, so no field is named. The mock does the same. |
| A gateway is of unicast class | `gateway_outside_subnet` | A client check could not tell this from the subnet rule. A subnet such as 100.1.1.1/2 reaches the loopback range. |

The specification has one code for a gateway, so every refusal of one uses it, as the mock already did. The client keeps its own
`gateway_not_usable` and `not_ipv4` for better text, and the shared test maps them.

Link-local addresses (169.254.0.0/16) are accepted, as the client accepted them. A prefix length of 31 or 32 is refused, as the specification's schema says.

#### Save: cut by a power loss

The suite cuts a save after each number of writes from 0 to 6, in two ways: the next write fails and changes nothing, or it
lands and its acknowledgement is lost. From four starting states it asks the boot's own decision what the store now holds.

A boot is never given a mixed set, also when the mixture has the check key of the old set, which the suite cuts at every write too. A
cut at 1 to 4 writes from an old set uses the defaults, and not the old set: the records are overwritten in place, the check key
first, so the old set is already gone. This is a limit, and it is the safe side of it.

#### Save: another session's save

`crux_config_service_save` writes every parameter that something marked unsaved. A session holding `config.save` can therefore
save part of a set between two of this service's `try_update` calls. The order makes that as harmless as a power
loss, and the suite lands a foreign save after each of the six updates, with and without a cut after it. The converse also
holds: `save_local` writes any mark that another part of the image made, so **a network save also saves other pending
configuration**. That is the Configuration service's design, and its document states it. Three effects follow, and none is
hidden by the routes:

| Limit | Consequence |
| --- | --- |
| The `unsaved` markers that `GET /api/v1/config` shows for those parameters are cleared by a network save | The configuration list. The mock does not model this: its `unsaved` follows only configuration saves. |

#### Save: state after a failure

`NetworkSettings.power_loss` fails a save at each of the six writes, runs the recovery command, and cuts it after 0 to 3 writes, in
both ways. What boots is the old set or the defaults, never the failed set. The suite also fails one write of the six, with and
without its record stored, on a store that then works again.

#### DHCP

An image with `CONFIG_CRUX_NETWORK_SETTINGS_DHCP` (Experimental, off by default) lets a user save DHCP in place of a static
address, with `network set dhcp` or `crux_network_settings_request_dhcp()`. An image without it behaves as before.

This replaces decision W8, which left DHCP for later. It narrows W7: a user's change still waits for a restart, but an address
that the server gives, changes or takes back applies at once, because the client may not use an address after its lease ends
([RFC 2131](https://www.rfc-editor.org/rfc/rfc2131) section 3.7).

#### Second interface: which address and interface Zephyr uses

The last column says what the
scenario `tests/framework/network_second` runs, on dummy interfaces, and what is known only by reading Zephyr's source.

| Case | What happens | Known by |
| --- | --- | --- |
| New connection or datagram to a host in one of the two networks | It leaves on that network's interface, with that interface's address as source | Scenario, UDP |
| The same to a host outside both | It leaves on the first interface, with its address, through its gateway. [Limits](network-settings-service.md#second-interface-router) | Scenario, UDP |
| The application binds a TCP socket to one address and connects | It leaves on the interface of that address, whatever the destination. From the second address only hosts in its own network can be reached | Reading: `net_context.c`, `arp.c` |
| The application binds a UDP socket to one address and calls `sendto()` without `connect()` | It keeps that address as source, and the interface follows the destination | Reading: `net_context.c` |
| The application binds a UDP socket to one address and calls `connect()` | As for TCP: it leaves on the interface of that address, whatever the destination | Reading: `net_context.c` |
| A packet for the address of one interface comes in on the other | Accepted, for every protocol. A host gets it there only with a route through the address of that port, because Zephyr answers ARP only for the port's own address | Accepted: scenario, TCP. The rest: reading, `ipv4.c`, `arp.c` |
| The answer to it | TCP and ping answer on the interface where the packet came in, from the address that was asked. A UDP socket on every address answers from the address of the interface that leads to the sender, so a service that needs the asked address binds one socket to each | Reading: `tcp.c`, `icmpv4.c`, `net_context.c` |
| Both ports on one subnet | Not supported. The settings refuse it, see the table above. While a lease causes it, new connections to that subnet leave on one interface only: with equal prefix lengths the last one in Zephyr's list that is up. Hosts that only the other port reaches get none. It gives neither redundancy nor more throughput | Refusal: Host suites. The rest: reading, `net_if.c` |

#### Limits

| Limit | Consequence |
| --- | --- |
| No saved change is applied live | W7 |
| The client does not check that a leased address is free | RFC 2131 section 4.4.1 advises the check. A product can turn on `CONFIG_NET_IPV4_ACD`; that combination was not run. |
| At Zephyr v4.5.0 a lease of more than about 49 days is renewed, and ends, earlier than the server said | `dhcpv4.c` computes the times in 32-bit milliseconds. Found by reading the source, not by a test. `network show` gives the server's time. |
| An address change can invalidate a certificate that names the old address | #190 states how the certificate model behaves. In the framework the certificate keeps the default address. |
| A save writes six records, the check key twice | One write more than the set has records, for each change. The wear on the target's flash was not measured. |
| The mock accepts `24.0` and `2.4e1` as 24, and the device refuses them | Its parser is `JSON.parse`. The difference is known and the specification says integer. |
| Timing, stack of the worker, and the time of the handlers on the target | Not measured |

#### Saving on the target

`NetworkSettings.no_provider` and `Web.network_no_provider` run exactly this on the Host.

#### What a composition needs: the Zephyr apply port

`tests/network_settings/zephyr` has eight cases for the `native_sim` loopback interface, which is the image's default. They
include a saved link-local address, an add that fails because held addresses fill both slots, and a netmask that Zephyr
gives to a held address in the same subnet, each followed by the fallback to the defaults, which the netmask case also
applies while the old address is still held. CI runs the suite as `network-settings-native`. `tests/framework/network_dhcp`
runs the DHCP port, with the framework's scenarios. No board has run the port.

#### What the product owns

| Limit | Consequence |
| --- | --- |
| The apply port | The product selects `CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR`, or implements both functions of `<crux/network_settings_apply_port.h>` in its adapter code. Until it does either, it selects `CONFIG_CRUX_NETWORK_SETTINGS_NO_APPLY` (`components/network_settings/src/network_settings_no_apply.c`). |
| Recovery after a bad change | `network recover` on the serial console ([Recovery](network-settings-service.md#recovery)), and the boot's fallback to the defaults when the saved set fails a check or the port refuses it ([Boot](network-settings-service.md#boot)). |

**Not covered:** a change that applies cleanly but leaves the device unreachable, such as a wrong gateway inside the subnet or a valid
address on the wrong network. The rules and the port accept it, the boot reports `SAVED`, and only `network recover` on the serial
console, or service access, undoes it.

#### Commands

**A bad address after a restart.** The rules refuse an address, prefix length or gateway that cannot work on any network, and
the boot refuses a set that is incomplete or does not match its check key ([Boot](network-settings-service.md#boot)). If the interface refuses the saved
set, the boot applies the defaults instead (`APPLY_FAILED`). An address that passes every rule but is wrong for the network
it is plugged into still applies, and then the device is unreachable over the network until `network recover` on the serial
console, followed by a restart, brings back the defaults ([Recovery](network-settings-service.md#recovery)). `network set` over SSH cannot undo it,
because no SSH session can reach the device.
