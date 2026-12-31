# Network settings service

Status: Host results, and the routes run over HTTPS on `native_sim` in [the services image](native-management-services.md) with a no-op apply port. The optional Zephyr apply port has a `native_sim` loopback suite. The framework composes the service with that port, and its scenario `tests/framework/network_settings` covers a change, a restart and a recovery on the loopback interface ([behaviour](framework/capabilities.md#network-address)). Nothing here has run on a board, and nothing has applied an address to a physical interface. Host and `native_sim` results are interim
results, and physical evidence stays tracked apart. Decisions W5 to W8 and W14 of [the frontend foundation
design](plans/web-frontend-foundation-design.md#network-settings) and [the owner's approval on #183](https://github.com/wonny-labs/crux/issues/183#issuecomment-6637976084)
are the basis. [DHCP](#dhcp) replaces W8 and narrows W7.

Owner: `components/network_settings`. Public header `<crux/network_settings.h>`, usage target `crux::network_settings`.
The routes are in `components/web/management/web_management_network.c` and are described in
[`web/api/openapi.yaml`](../web/api/openapi.yaml). The commands `network show`, `network set` and `network recover` are `<crux/network_settings_cli.h>`.

## What is built, faked and untested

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
| Saving on the target | Only with the Settings File provider: [Saving on the target](#saving-on-the-target) | |
| Applying saved values on RT1060-EVKB | **Not run.** It needs separately approved physical evidence. | |

## Structure

```mermaid
flowchart TB
    browser["Browser"] --> core["Web core: path, body limit, session, access class"]
    core -->|"network.read, network.write"| routes["web_management_network.c"]
    routes --> reader["web_management_network_json.c: bounded reader"]
    routes --> service["crux::network_settings"]
    cli["CLI registry: network show and set, serial and SSH; network recover, serial only"] --> service
    service --> check["Rules, address text, check key: pure functions"]
    service -->|"crux_access_check"| access["crux::access"]
    service -->|"try_read, try_update, save_local"| cfg["crux::config_service"]
    cfg --> mech["crux::configuration"] --> store["Provider, or the no-provider port"]
    service -->|"public port header"| port["apply, running: native code of the product"]
    service -->|"private port"| events["security events"]
    boot["Boot, before the services start"] --> service
    boot -->|"crux_config_load"| mech
    boot --> port
```

`crux_netif` stays read-only and no native type reaches a public header. The apply port is the public
`<crux/network_settings_apply_port.h>` (Experimental; ADR-0004 decision C3): two declarations,
`crux_network_settings_port_apply` and `crux_network_settings_port_running`, that the product implements with its own
native code. An image with DHCP also has the three functions of `<crux/network_settings_dhcp_port.h>`
([DHCP](#dhcp)), and one with a second interface those of `<crux/network_settings_second_port.h>`
([Second interface](#second-interface)). The event port stays private in `components/network_settings/src/network_settings_port.h`.

## The five parameters

They are `U32` and `BOOL` parameters of the Configuration contract. They sit in the composition's table for the Configuration
service, under the permission `network.private`, which no role holds, so no session lists or changes one through the
configuration routes. `crux_network_settings_entries()` returns them, and the composition copies them into its table.

| Order | Key | Type | Holds | Default |
| --- | --- | --- | --- | --- |
| 1 | `net.address` | U32 | The address, as a number | 0 |
| 2 | `net.prefix` | U32 | The prefix length | 0 |
| 3 | `net.gateway` | U32 | The gateway, and 0 for none | 0 |
| 4 | `net.check` | U32 | The check key over the three above | 0 |
| 5 | `net.use_saved` | BOOL | Whether the next boot may apply the set | false |

The defaults mean "nothing saved". They are not the composition's address, which `crux_network_settings_boot()` takes
separately, so an empty store can never look like a saved set.

The check key is a 32-bit mix of a fixed tag and the three values: FNV-1a, then the finaliser of MurmurHash3. It tells a set
made of parts of two sets from a whole one, but not always: two sets can share a 32-bit key, as 10.0.225.100/23 and
10.243.205.41/17 do, both without a gateway. A save therefore [stores a key of zero](#save), which no set has, before it writes a
value. The key is not a defence against anyone who can write the store, who can also write a matching key.

A saved choice of DHCP uses the same five parameters: address, prefix length and gateway are 0, and the check key is that of
a second tag. No static set can have these values, because 0.0.0.0 fails the [rules](#rules).

## Rules

One definition, `crux_network_settings_validate()`, decides. The web routes, the command line and the boot all call it, and
`tests/network_settings/validation-vectors.tsv` holds the TypeScript client to the same lines.

| Rule | Finding | Notes |
| --- | --- | --- |
| The text of an address is four decimal octets of 0 to 255, no leading zero, no sign, no space | `400` `bad_request` | The reader refuses the body, so no field is named. The mock does the same. |
| The address is of unicast class: first octet not 0 or 127, and below 224 | `not_unicast` | Leaves out 0.0.0.0/8, loopback, multicast, the reserved range and the all-ones address |
| With a usable prefix length, the address is not the subnet's network or broadcast address | `not_unicast` | |
| The prefix length is 1 to 30 | `prefix_not_usable` | A negative or very large number is a value and gets this code, not `bad_request` |
| A gateway is not 0.0.0.0 | `gateway_outside_subnet` | Leaving the member out is how to say no gateway |
| A gateway is not the address | `gateway_outside_subnet` | |
| A gateway is of unicast class | `gateway_outside_subnet` | A client check could not tell this from the subnet rule. A subnet such as 100.1.1.1/2 reaches the loopback range. |
| With a usable prefix length, a gateway is inside the address's subnet and is not its network or broadcast address | `gateway_outside_subnet` | |
| A gateway is checked without a usable prefix length only for class, 0.0.0.0 and equality | | There is no subnet to compare with |

The specification has one code for a gateway, so every refusal of one uses it, as the mock already did. The client keeps its own
`gateway_not_usable` and `not_ipv4` for better text, and the shared test maps them.

Link-local addresses (169.254.0.0/16) are accepted, as the client accepted them. A prefix length of 31 or 32 is refused, as the specification's schema says.

## Boot

`crux_network_settings_boot()` runs before the Configuration service starts, because after that the service owns the
parameters and no thread loads one. It loads the five parameters, decides, and applies through the port.

```mermaid
flowchart TD
    start["Load the five records"] --> ns{"Any load: not supported?"}
    ns -->|"yes"| r_ns["NOT_SUPPORTED: no provider"]
    ns -->|"no"| err{"Any load: another error?"}
    err -->|"yes"| r_err["STORE_ERROR"]
    err -->|"no"| none{"All five missing?"}
    none -->|"yes"| r_none["NOT_STORED: a device that never saved"]
    none -->|"no"| rej{"Any record invalid?"}
    rej -->|"yes"| r_rej["RECORD_INVALID"]
    rej -->|"no"| flag{"Flag record present and false?"}
    flag -->|"yes"| r_dis["DISABLED: a recovery, or a save that failed at the flag"]
    flag -->|"no"| miss{"Any record missing?"}
    miss -->|"yes"| r_inc["INCOMPLETE: a mixed set"]
    miss -->|"no"| dhcp{"All three zero with the check key of DHCP, in an image with DHCP?"}
    dhcp -->|"yes"| client{"Client starts?"}
    client -->|"yes"| r_dhcp["SAVED_DHCP: source saved"]
    client -->|"no"| r_apply
    dhcp -->|"no"| val{"Values pass the rules?"}
    val -->|"no"| r_val["VALUES_INVALID"]
    val -->|"yes"| chk{"Check key matches?"}
    chk -->|"no"| r_chk["CHECK_MISMATCH"]
    chk -->|"yes"| apply{"Port applies the saved set?"}
    apply -->|"yes"| saved["SAVED: source saved"]
    apply -->|"no"| r_apply["APPLY_FAILED: defaults are applied"]
    r_ns & r_err & r_none & r_rej & r_dis & r_inc & r_val & r_chk --> def["Apply the defaults: source default"]
```

| Reason | What it means | What the device runs |
| --- | --- | --- |
| `SAVED` | Every check passed | The saved set |
| `SAVED_DHCP` | DHCP was saved, and its client started | The address of a lease, and none until a server gives one |
| `NOT_STORED` | Nothing was ever saved | Defaults |
| `NOT_SUPPORTED` | The composition links no Configuration provider | Defaults |
| `STORE_ERROR` | A record could not be read | Defaults |
| `RECORD_INVALID` | A record is torn or of another type | Defaults |
| `DISABLED` | The flag is false: `network recover` ran, or a save failed at the flag | Defaults |
| `INCOMPLETE` | Some records exist and others do not | Defaults |
| `VALUES_INVALID` | The values fail the rules, as another firmware's might. Also a saved DHCP in an image without it. | Defaults |
| `CHECK_MISMATCH` | The check key is not that of the values | Defaults |
| `APPLY_FAILED` | The port refused the saved set, or could not start DHCP | Defaults, and the choice stays saved |

If the port refuses the defaults too, nothing applies, the report says so (`applied` false), and `GET` shows no running
values. `crux_network_settings_boot_report()` returns the decision for the composition to log. No security event is recorded at
boot: the identifiers of the contract name a change, a failed save and a recovery, and no session exists.

## Save

A `PUT` is checked and queued on the server thread, and a worker saves it. The save has four phases, each a save of its own
through `crux_config_service_save_local()`, so each is a point where the power can fail. The parameters of a phase are
updated in memory and written only after the phase before has been acknowledged, **whatever the order of the composition's
table**.

```mermaid
sequenceDiagram
    participant S as Server thread
    participant W as Worker
    participant C as Configuration service
    participant P as Provider
    S->>S: permission, rules, provider, one save at a time
    S-->>S: 202 pending
    S->>W: signal
    W->>C: try_update check key = 0
    W->>C: save_local
    C->>P: write 1
    W->>C: try_update address, prefix, gateway
    W->>C: save_local
    C->>P: write 2, 3, 4
    W->>C: try_update check key of the set
    W->>C: save_local
    C->>P: write 5
    W->>C: try_update flag = true
    W->>C: save_local
    C->>P: write 6
    W->>W: one event: network.changed, or network.save_failed
```

What makes a mixed set unbootable is the check key of zero. The order has two jobs. While the values are a mixture the stored key
is zero, so a stored set can only match its check key once everything the key covers is written. And the flag, which the recovery command saves false, is set true
only after a whole set, and a save that fails at the flag [takes it back](#state-after-a-failure): neither an interrupted nor a failed
save after `network recover` turns a saved set back on.

### Cut by a power loss

The suite cuts a save after each number of writes from 0 to 6, in two ways: the next write fails and changes nothing, or it
lands and its acknowledgement is lost. From four starting states it asks the boot's own decision what the store now holds.

| Store before | 0 writes | 1 to 4 writes | 5 writes | 6 writes |
| --- | --- | --- | --- | --- |
| Empty | Not stored | Incomplete: defaults | Incomplete: defaults | New set |
| Old set, flag true | Old set | Check mismatch: defaults | **New set**, whole | New set |
| Old set, flag false (recovered) | Disabled: defaults | Disabled: defaults | Disabled: defaults | New set |
| Only the flag, false | Disabled: defaults | Disabled: defaults | Disabled: defaults | New set |

A boot is never given a mixed set, also when the mixture has the check key of the old set, which the suite cuts at every write too. A
cut at 1 to 4 writes from an old set uses the defaults, and not the old set: the records are overwritten in place, the check key
first, so the old set is already gone. This is a limit, and it is the safe side of it.

### Another session's save

`crux_config_service_save` writes every parameter that something marked unsaved. A session holding `config.save` can therefore
save part of a set between two of this service's `try_update` calls. The order makes that as harmless as a power
loss, and the suite lands a foreign save after each of the six updates, with and without a cut after it. The converse also
holds: `save_local` writes any mark that another part of the image made, so **a network save also saves other pending
configuration**. That is the Configuration service's design, and its document states it. Three effects follow, and none is
hidden by the routes:

| Effect | Where it shows |
| --- | --- |
| A session holding only `network.write` can cause another session's pending configuration changes to be persisted, without `config.save` | A change that an administrator made and had not yet saved |
| `save_local` records no `config.saved` event, so those parameters are persisted with only `network.changed` (or `network.save_failed`) in the log, which does not name them | The security event log |
| The `unsaved` markers that `GET /api/v1/config` shows for those parameters are cleared by a network save | The configuration list. The mock does not model this: its `unsaved` follows only configuration saves. |

A composition that cannot accept the first effect has to keep configuration changes and network changes apart in time, which
the service cannot enforce.

### State after a failure

After a failed save the service shows no saved set and `save: failed`: stored bytes may have changed, so it cannot say that the
stored set is whole.

The worker also makes the failed set unusable, before it reports the failure:

| Step | When | Why |
| --- | --- | --- |
| 1. Update the flag in memory to **false** | When the save had set it true in memory, which is its fourth phase | The mark would store the flag true for a failed set. False is also right when the old flag was true: the old set is overwritten by then. |
| 2. Update the check key in memory to **zero**, which is never a valid key | When the save had put the new key in memory, which is its third phase | The mark is the new check key. The next save of any session would write it and complete the set. |
| 3. Save once more, which writes both, and any mark of another session | After step 2, when the zero is in memory | The store may already hold the new key or the flag: a write that reported an error may have landed, or another session's `config.save` may have written the mark first. Without the zero in memory this save would itself write the new key. |

The store and the next boot after a save that failed at one write, when the store then works:

| Failed write | The check key and the flag in the store | Next boot |
| --- | --- | --- |
| 1, the zero check key | As before the save. Zero, when the write landed. | The old set, or the defaults when it was not usable. The defaults, when the write landed. |
| 2 to 4, the values | Zero. The flag as before. | Defaults |
| 5, the new check key | Zero. The flag as before. | Defaults |
| 6, the flag | Zero, and false | Defaults |

A save that fails before its third phase makes no extra save: the store holds the zero already, or the old set, which may still be
whole.

The recovery command also updates the check key to zero first when the last save failed, so that a power loss after its first write
cannot make the failed set bootable. When that update is refused, the command saves nothing and fails. The next save starts with the
same update, and also saves nothing when it is refused. The next save, by `PUT` or `network set`, that reaches its third phase replaces the zero with the key of its own set.

**What remains.** The invalidation is one attempt. The set that the display calls failed is complete in the store, and boots, when
its values and its new check key were stored, the stored flag is true, and one of these holds:

- The save of the zero fails: the store refuses it, or refuses a parameter that stands before it in the table, or the Configuration
  service stays busy. The mark stays, so the next save of any session that succeeds stores the zero. Until then a reset boots the set.
- The zero does not reach the memory of the Configuration service, because it stays busy for longer than the bounded wait of the
  update, or answers that it is not ready. The new check key may then still be marked, and so may the flag as true, and another
  session's save can still write them.
- The power is lost before the zero is stored. The save was still `pending` then, and no failure had been reported.

The operator's way out of all three is another save, or `network recover`, that succeeds.

The flag can stay true although `network recover` had set it to false: a later save fails at the flag, and the Configuration service
is too busy to take the flag back but then takes the zero. The failed set does not boot. The next save boots its own set from its
third phase on, as on a store that was never recovered.

The old set can be lost later than the failure: when the first write, of the zero, fails and changes nothing, the old set is whole
and boots, but the zero stays marked, and the next save of any session writes it. That is the safe side. The display already says that no set is saved.

`NetworkSettings.power_loss` fails a save at each of the six writes, runs the recovery command, and cuts it after 0 to 3 writes, in
both ways. What boots is the old set or the defaults, never the failed set. The suite also fails one write of the six, with and
without its record stored, on a store that then works again.

## Recovery

| Item | Rule |
| --- | --- |
| Command | `network recover`, on the serial channel only, with `network.write`, no arguments, or `port2` for a [second interface](#second-interface). It exists in no form on SSH and is hidden from a session without the permission. |
| Effect | Saves `net.use_saved` as false, alone, or after a check key of zero when the last save failed, and records `network.saved_ignored`. The saved values stay stored and unused. |
| Undo | The next successful save sets the flag back to true as its last record. |
| Failure | One fixed line, `not saved, run the command again`, `network.save_failed`, and the session goes on. The flag may or may not be stored. |
| With a save queued or running | `busy, try again` |
| After a failed recovery | `GET` still shows the saved set, or none when the last save had failed. This is the opposite of a failed save: the flag may or may not be stored, the command told the operator to run it again, and the saved set is the state before it ran |
| With no provider | `nothing can be saved on this device` |

It waits on storage, so it runs on the console's own thread and never on the server thread. A composition with no serial console
needs another recovery path, or a wrong address needs service access.

## DHCP

An image with `CONFIG_CRUX_NETWORK_SETTINGS_DHCP` (Experimental, off by default) lets a user save DHCP in place of a static
address, with `network set dhcp` or `crux_network_settings_request_dhcp()`. An image without it behaves as before.

This replaces decision W8, which left DHCP for later. It narrows W7: a user's change still waits for a restart, but an address
that the server gives, changes or takes back applies at once, because the client may not use an address after its lease ends
([RFC 2131](https://www.rfc-editor.org/rfc/rfc2131) section 3.7).

| Item | Rule |
| --- | --- |
| Default | Always the static address of the composition. `network recover` returns to it, so the serial console always gives a known address. |
| No lease | No address. The client keeps asking, at most about 65 s apart, and the device never takes the default or a link-local address by itself: two devices on the same default address would disturb each other. |
| Client | Zephyr's own DHCPv4 client. It renews the lease, removes the address when the lease ends, and asks again when the link returns. |
| Taken from the server | Address, netmask and gateway. DHCP is not authenticated, so the build refuses the Zephyr options that take a time, name or log server from it. |
| Switching | The choice of DHCP replaces the saved static set. `network set <address>` replaces the choice of DHCP. Both use the same [save](#save) and its guarantees: after a power cut the next boot has the old choice, the new one or the defaults. |
| Older firmware | It finds an address of 0.0.0.0, reports `VALUES_INVALID` and uses its defaults. Settings that older firmware saved load unchanged. |

`crux_network_settings_lease()` reports the lease: none, searching, held with the time left, or link down. The time left is
`CRUX_NETWORK_LEASE_NO_END` for a lease without end.

The web routes have no DHCP mode. `GET` shows the leased address as `running` and no `saved`, and `reboot_required` is true when
the next boot changes between static and DHCP. `PUT` saves a static address, which ends DHCP at the next restart.

## Second interface

An image with `CONFIG_CRUX_NETWORK_SETTINGS_SECOND` (Experimental, off by default) gives a second network interface an
address of its own, static or, in an image with [DHCP](#dhcp), by DHCP. Its functions are in
`<crux/network_settings_second.h>`. An image without the option builds none of this, and the first interface keeps its
commands, its five parameters and their meaning in both, so settings that are already saved load unchanged.

| Item | Rule | Reason |
| --- | --- | --- |
| Gateway | Only the first interface has one. A router that a DHCP server names on the second is not used. | One way out to a host outside both networks: [the default router](#second-interface-router) |
| Forwarding | No IP unicast forwarding between the two. The option excludes `CONFIG_NET_IPV4_FORWARDING` and `CONFIG_NET_IPV6_FORWARDING`. | The two networks stay apart |
| Networks | The two must not overlap | A sender chooses its interface by the network ([RFC 1122](https://www.rfc-editor.org/rfc/rfc1122) section 3.3.1.1), so with an overlap a new connection can leave on the [wrong one](#second-interface-addresses) |
| Default | A static address that the composition gives, in a network of its own | A known address without a server |
| Save, recovery and events | One of its own, with the same permissions and worker. An event of it has the subject `port2`. | |
| Web routes | None. `PUT /api/v1/network` for the first interface answers `rule_not_met` for `address` when the network is the second one's. | |

**What is stored.** One text under the key `net.port2`, which takes one of the 32 places of the configuration table:
`198.18.5.20/24`, `dhcp`, or empty after a recovery. One record is written whole or not at all, so the choice needs neither the
check key nor the flag of the [five parameters](#the-five-parameters). The boot accepts only the exact text that a save writes; any
other gives `VALUES_INVALID` and the defaults. When a write fails, the service writes the earlier text back, because
the failed write may have landed. When that fails too, `network show` reads `saved: none` until the next save that succeeds.
Any later save of the configuration, also one of another parameter, then stores the text that stayed in memory: the earlier one, or
the choice that failed when the service could not put the earlier one back.
Firmware without the option ignores the record.

**When the networks overlap:**

| Where it is found | What happens |
| --- | --- |
| A request for either interface | Refused with `subnet_in_use`. It is compared with the static network that the other interface gets at the next boot: the one being saved, else the saved one, else the default. An interface with DHCP saved is not compared. |
| The boot, with a static first interface | The first keeps its address. The second uses its default (`OVERLAP`), and has no address when that overlaps too. |
| A lease, while the device runs | `crux_network_second_check_leases()`, which the composition calls periodically, stops the client of the interface with DHCP, of the second when both have it, and starts it again after 5 minutes. The lease reads `refused` in between. An overlap can last until the next call. |
| A lease whose netmask has no prefix length, such as `255.0.255.0` | It has no network to compare. The same call stops the client that holds it, on either interface, and starts it again after 5 minutes. |

**The default network of the second interface.** With a static second interface, the first one gives up a lease in the second one's network,
also while the second one's cable is unplugged. It then has no address. If management is limited to the first interface, the
device can be reached only on the serial console until its server gives another network or `network set port2` and a restart
move the second interface. Choose a default network for the second interface that no DHCP server at the sites of the product
gives, and not a common one such as `192.168.0.0/24`, `192.168.1.0/24` or `10.0.0.0/24`.

To give one interface the network of the other, move the other one first, by one request each; both apply at the same restart.

**Zephyr's interfaces.** The [Zephyr apply port](#the-zephyr-apply-port) finds the second interface by the devicetree chosen node
`crux,network-port2`. The first is Zephyr's default interface, which is the first one of the list that the link sorts by name, unless
`CONFIG_NET_DEFAULT_IF_*` or `net_if_set_default()` says otherwise. When the two are the same interface, the first
one gets no address and the boot reports it. A board with two Ethernet controllers therefore sets its default interface
before the boot call. The build refuses `CONFIG_NET_IF_MAX_IPV4_COUNT` below 2, and `CONFIG_NET_DEFAULT_IF_UP`, with which
the default interface is the first one that is up and so changes with the cables.

<a id="second-interface-router"></a>
**A host outside both networks.** Zephyr does not look at the gateway of an interface when it picks one for a new connection. It
takes the interface of its default router, and without one the address with the most leading bits in common with the host, which
can be the second interface's. The Zephyr apply port therefore registers the gateway of the first interface as Zephyr's default
router. Zephyr uses it with `CONFIG_NET_IPV4_ROUTE`, which is on by default in an image with ARP, so with Ethernet, and which
the build requires. Limits:

- With DHCP on the first interface, Zephyr's client sets the gateway alone. The default router follows when the running values or the
  lease are next read, as `crux_network_second_check_leases()` does. Until then the choice is the one by leading bits.
- While the first interface has no gateway or no address, that choice remains too, and such a host cannot be reached.
- With DHCP on the second interface, the router that its server names stays set as its gateway until the same next read.
- The default router takes one place of `CONFIG_NET_MAX_ROUTERS`, which IPv6 routers share. Without a free place the port logs an error.
- A reply on the second interface to a host outside both networks asks for the first interface's gateway on the second one's
  network, so it does not arrive.
- An application with its own apply port registers the router itself.

<a id="second-interface-addresses"></a>
**Which address and interface Zephyr uses.** [RFC 1122](https://www.rfc-editor.org/rfc/rfc1122) section 3.3.4 describes a host with
several addresses. It lets the host choose whether it accepts a packet for the address of another interface (the weak end-system
model) or drops it (the strong one). Zephyr v4.5.0 accepts it, and Crux does not change that. The last column says what the
scenario `tests/framework/network_second` runs, on dummy interfaces, and what is known only by reading Zephyr's source.

| Case | What happens | Known by |
| --- | --- | --- |
| New connection or datagram to a host in one of the two networks | It leaves on that network's interface, with that interface's address as source | Scenario, UDP |
| The same to a host outside both | It leaves on the first interface, with its address, through its gateway. [Limits](#second-interface-router) | Scenario, UDP |
| The application binds a TCP socket to one address and connects | It leaves on the interface of that address, whatever the destination. From the second address only hosts in its own network can be reached | Reading: `net_context.c`, `arp.c` |
| The application binds a UDP socket to one address and calls `sendto()` without `connect()` | It keeps that address as source, and the interface follows the destination | Reading: `net_context.c` |
| The application binds a UDP socket to one address and calls `connect()` | As for TCP: it leaves on the interface of that address, whatever the destination | Reading: `net_context.c` |
| A packet for the address of one interface comes in on the other | Accepted, for every protocol. A host gets it there only with a route through the address of that port, because Zephyr answers ARP only for the port's own address | Accepted: scenario, TCP. The rest: reading, `ipv4.c`, `arp.c` |
| The answer to it | TCP and ping answer on the interface where the packet came in, from the address that was asked. A UDP socket on every address answers from the address of the interface that leads to the sender, so a service that needs the asked address binds one socket to each | Reading: `tcp.c`, `icmpv4.c`, `net_context.c` |
| Both ports on one subnet | Not supported. The settings refuse it, see the table above. While a lease causes it, new connections to that subnet leave on one interface only: with equal prefix lengths the last one in Zephyr's list that is up. Hosts that only the other port reaches get none. It gives neither redundancy nor more throughput | Refusal: Host suites. The rest: reading, `net_if.c` |

**Services on the second interface.** A listener on every address answers on both interfaces. `CONFIG_CRUX_NETWORK_SETTINGS_SECOND_FILTER` adds `crux_network_second_refuse_tcp()`
(`<crux/network_settings_second_filter.h>`), which drops the TCP packets for the ports that the composition names when they come in on the
second interface. It is a rule of Zephyr's packet filter, a documented Zephyr option, and covers IPv4. It matches the network interface of the chosen
node only: a VLAN on the same port is an interface of its own, and its packets are not covered. When the node has no network
interface, the call logs an error and the rule matches nothing. The [receive limit](networking-contract.md#receive-limit) excludes
Zephyr's packet filter, so an image cannot have it together with this filter.

## Commands

`network show` and `network set` are the command line's form of `GET` and `PUT /api/v1/network`, on serial and SSH. They
call the same service functions with the same permissions, so the service applies the same rules, the same busy state and
the same events. Neither waits on storage.

| Command | Permission | Success | Refusals |
| --- | --- | --- | --- |
| `network show` | `network.read` | Five lines, status 0 | `busy, try again` and `command failed`, status 1; `service unavailable` |
| `network set <address>/<prefix length> [<gateway>]` | `network.write` | `accepted: <values> applies at the next restart`, status 0 | Below |
| `network set dhcp` | `network.write` | `accepted: dhcp applies at the next restart`, status 0 | `DHCP is not available in this image`, `command failed`, status 1; then rows 3 and 4 below |

`network show` prints, in this order: `running: <values>` or `running: none`; `saved: <values>` or `saved: none`;
`source: saved` or `source: default`; `restart needed: yes` or `no`; and `last save: none`, `pending` or `failed`. Each
line is the `GET` member of the same name ([Routes](#routes)). `<values>` is `<address>/<prefix length>`, followed by
` gateway <address>` when there is one.

A saved choice of DHCP reads `saved: dhcp`. An image with DHCP adds `mode: static` or `mode: dhcp`, and with DHCP running one
more line: `lease: held, <seconds> s left`, `lease: held, no end`, `lease: none, searching` or `lease: none, link down`.

With a [second interface](#second-interface), `network set port2 <address>/<prefix length>`, `network set port2 dhcp` and
`network recover port2` do for it what the commands without the word do for the first. `network show` then prints its lines
too, each after `port2 `, and a lease can also read `lease: none, refused: in the network of the other
port, or no usable netmask`.

The answers of `network set`, in the order they are decided:

| Order | Condition | Answer | `exec` status |
| --- | --- | --- | --- |
| 1 | Not one or two arguments; no `/`; an address that is not a dotted quad as `PUT` reads it; a prefix length that is not decimal digits without a sign or a leading zero, or is over 4294967295 | `usage: network set: ...` | 2 |
| 2 | A rule fails | One line `rejected: <field> <code>` for each finding, with the field and code names of `PUT`, in its order, then `command failed` | 1 |
| 3 | There is no Configuration provider | `nothing can be saved on this device`, `command failed` | 1 |
| 4 | A save is queued or running, or a recovery is | `busy, try again`, `command failed` | 1 |
| 5 | None of these | `accepted: ...` | 0 |

A service that has not started answers `service unavailable`. A session without the permission does not see the command
(`unknown command`, status 127), and Access records the denial. Rows 1 and 2 differ from `PUT` in one case: a prefix length
with a sign or over 4294967295 is a usage error here and `prefix_not_usable` on the web; both refuse it. The address text
follows the prefix notation of [RFC 4632](https://www.rfc-editor.org/rfc/rfc4632) section 3.1, written with the interface's
own address.

**A session whose own address changes.** No saved change applies live (W7), so `network set` never cuts off the session that
runs it, on SSH or on the web. With DHCP, a lease that ends or changes does. The session goes on, and when the port reports a running address, `network show` reads
`restart needed: yes`; with the no-op port it reads `no`. The restart ends every session
anyway, and a client then connects to the new address. Until the restart, the device answers at the running address.

**A bad address after a restart.** The rules refuse an address, prefix length or gateway that cannot work on any network, and
the boot refuses a set that is incomplete or does not match its check key ([Boot](#boot)). If the interface refuses the saved
set, the boot applies the defaults instead (`APPLY_FAILED`). An address that passes every rule but is wrong for the network
it is plugged into still applies, and then the device is unreachable over the network until `network recover` on the serial
console, followed by a restart, brings back the defaults ([Recovery](#recovery)). `network set` over SSH cannot undo it,
because no SSH session can reach the device.

## Routes

| Route | Access class | Success | Refusals |
| --- | --- | --- | --- |
| `GET /api/v1/network` | `network.read` | `200`, the state | `401`, `403`, `503` |
| `PUT /api/v1/network` | `network.write` | `202` `{"state":"pending"}` | `400`, `401`, `403`, `413`, `501`, `503` |

The access class is a permission, so the core enforces it before the handler and records a denial. The service checks it again.
Neither route is on `components/web/reviewed-routes.txt`, which lists session-only and public routes.

The answers of `PUT`, in the order they are decided:

| Order | Condition | Answer |
| --- | --- | --- |
| 1 | The body is over 256 bytes | `413` `payload_too_large`, from the core, before any session lookup |
| 2 | The content type is not `application/json`, or the body is not one object of `address`, `prefix_length` and an optional `gateway`, or an address is not a dotted quad | `400` `bad_request` |
| 3 | A rule fails | `400` `invalid_field`, with a field for each finding, in the order address, prefix length, gateway |
| 4 | There is no Configuration provider | `501` `not_supported` |
| 5 | A save is queued or running, or a recovery is | `503` `busy`, with `Retry-After` |
| 6 | None of these | `202` |

The connection closes after every answer to a `PUT`, as after every update of the other management routes. Nothing here is a
secret, so nothing needs wiping.

`GET` shows what the specification holds:

| Member | When | Meaning |
| --- | --- | --- |
| `running` | The port reports an IPv4 address | What the port reports, which is what the boot applied |
| `saved` | The next boot would apply a saved static set | The stored, checked set |
| `source` | Always | `saved` or `default`: what the boot applied. `default` also when nothing applied, as on the no-op apply port, whose boot report reads `applied` false. |
| `reboot_required` | Always | The next boot would apply values other than the running ones, or change between static and DHCP. Otherwise false while `running` is absent. |
| `save` | Pending, or failed | `pending` from the request until the worker ends, `failed` until the next accepted request |

```mermaid
stateDiagram-v2
    [*] --> None: boot
    None --> Pending: PUT accepted
    Failed --> Pending: PUT accepted
    Pending --> None: the four phases are acknowledged, with network.changed
    Pending --> Failed: a phase fails, with network.save_failed
    None --> None: PUT refused
    Pending --> Pending: PUT gets 503 busy
```

Applying no saved change live is W7: a change cannot cut off the user's own session. `reboot_required` tells a client that the saved
values wait for a reset. This service does not reboot: the [reboot service](reboot-service.md) does, and its wait for pending saves asks `crux_network_settings_save_pending()`, which is true while a save or a recovery is queued or running.

## Security events

| Event | When | Result | Fields |
| --- | --- | --- | --- |
| `network.changed` (0x0800) | A save ends and the whole set is stored | OK | User and channel from the session that asked |
| `network.save_failed` (0x0801) | A save or a recovery fails | FAILED | The same |
| `network.saved_ignored` (0x0802) | The recovery command saved the flag false | OK | The same |

An event carries no address, no prefix length and no subject. A refused request leaves no event of this service: Access records the
denial, and a refusal for a rule is not a change. Every accepted request ends in exactly one event. A session that ended before
the worker ran leaves the event with no origin and no user, as the configuration service does.

## Limits

| Limit | Consequence |
| --- | --- |
| **Saved values apply at any later reset**, a power cut included, and not only after the reboot that the user meant | `GET` and the network screen show the difference. An unintended reset can still apply a wrong address. |
| A composition with no serial console | It needs another recovery path, or service access |
| No saved change is applied live | W7 |
| DHCP is not authenticated | Any device on the network can answer as a server and give a wrong address or gateway. Use DHCP only on a network that you trust. |
| The client does not check that a leased address is free | RFC 2131 section 4.4.1 advises the check. A product can turn on `CONFIG_NET_IPV4_ACD`; that combination was not run. |
| In a static start of an image with DHCP, DHCP messages may leave the port, and a lease may be taken for a short time, until `crux_network_settings_boot()` stops the client | Zephyr's network configuration starts its client before `main()`. A composition whose store cannot start still has to stop it: apply the defaults through the port, or call `crux_network_settings_port_dhcp_stop()` when the defaults are not usable. The framework does both. |
| At Zephyr v4.5.0 a lease of more than about 49 days is renewed, and ends, earlier than the server said | `dhcpv4.c` computes the times in 32-bit milliseconds. Found by reading the source, not by a test. `network show` gives the server's time. |
| An address change can invalidate a certificate that names the old address | #190 states how the certificate model behaves. In the framework the certificate keeps the default address. |
| A listener bound to a fixed address does not follow a change | Leave `CONFIG_CRUX_SSH_BIND_ADDRESS` empty, and give the applied address to `crux_web_start()` in `bind_address` ([listen address](web-contract.md#where-the-server-listens)). The framework does both, and its build refuses another value. |
| The records are overwritten in place | A save cut in the middle uses the defaults and not the old set |
| A save writes six records, the check key twice | One write more than the set has records, for each change. The wear on the target's flash was not measured. |
| A network save also saves other marks, and a session's `config.save` also writes this service's marks | The Configuration service's design. The order of the phases covers the second. The first persists other sessions' pending changes without `config.save` and without a `config.saved` event, and clears their `unsaved` markers: [Another session's save](#another-sessions-save) |
| The zero check key after a failed save is one attempt | When it cannot be stored, the failed set can boot: [State after a failure](#state-after-a-failure) |
| After a failed save the display says `saved` is absent until the next successful save, by `PUT` or `network set`, or a restart that finds a whole set | [State after a failure](#state-after-a-failure) |
| The five parameters belong to this component's storage | One instance for the program. A second table cannot hold them. |
| No role may hold `network.private` | A role that held it would list and edit the five parameters through the configuration routes, without the check key |
| `crux_network_settings_recover` waits on storage, up to the Configuration service's 5 s and this service's own bounds | Never on the server thread |
| The mock accepts `24.0` and `2.4e1` as 24, and the device refuses them | Its parser is `JSON.parse`. The difference is known and the specification says integer. |
| Timing, stack of the worker, and the time of the handlers on the target | Not measured |

## Saving on the target

A target saves only with the Settings File provider of Configuration. Its tier, evidence and limits are in the `configuration` row of
[component readiness](component-readiness.md). A composition without it selects `crux_configuration_no_provider`, and then:

| Operation | Result |
| --- | --- |
| Boot | Every load returns not supported. The defaults apply, reason `NOT_SUPPORTED`. |
| `GET` | `200` with `source` `default` and no `saved` |
| `PUT` | `400` for a body or a rule, otherwise `501` `not_supported`. Nothing is queued. |
| `network recover` | `nothing can be saved on this device` |

`NetworkSettings.no_provider` and `Web.network_no_provider` run exactly this on the Host.

## What a composition needs

| Item | Where |
| --- | --- |
| Boot order: Access, the Configuration provider, `crux_network_settings_boot()`, `crux_config_service_start()` on a table that holds `crux_network_settings_entries()`, `crux_network_settings_start()`, `crux_network_settings_start_worker()` | `crux/network_settings.h` |
| A provider of the apply port: `crux_network_settings_port_apply` and `_port_running`. On Zephyr, `CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR` builds Crux's port on the default interface ([below](#the-zephyr-apply-port)). `crux_network_settings_no_apply` for a composition that applies nothing: it returns false for every apply, so the boot report reads `applied` false, `source` default and, when saved values exist, reason `APPLY_FAILED`, and `GET` shows no running values. Exactly one of the three: the product's own port, the Zephyr port or the no-op port. | The public `<crux/network_settings_apply_port.h>` (the product defines both functions), and the private `network_settings_port.h` for the event port |
| With DHCP: the DHCP port. The Zephyr apply port brings it; a product with its own apply port implements all three functions. No start step may wait for an address without a limit. | The public `<crux/network_settings_dhcp_port.h>` |
| A provider of the event port: `crux_network_settings_security_events` | The same |
| `network.read` and `network.write` in the roles that may see and change the address, and no role with `network.private` | The product's policy |
| The commands. `CONFIG_CRUX_NETWORK_SETTINGS_CLI`, on by default with a console, puts them in the image as the module record `crux_network_settings`; a composition that passes the module records to `crux_cli_init()` has them. One that passes `crux_network_settings_cli_commands()` itself sets the symbol to `n`, because the registry refuses a command that is there twice. | [Command line contract](cli-contract.md#registering-module-commands-at-build-time), `crux/network_settings_cli.h` |
| Compile `CRUX_WEB_MANAGEMENT_NETWORK_SOURCES` with the management sources, and name `CRUX_WEB_MANAGEMENT_NETWORK_ROUTES` to `crux_web_routes(... SOURCES ...)` | `components/web/management/sources.cmake` |
| Link `crux::network_settings`, `crux::config_service`, `crux::sync` and `crux::thread` | The composition |

### The Zephyr apply port

`CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR` (Experimental, off by default) builds
`components/network_settings/ports/zephyr/network_settings_apply_zephyr.c`. It needs `CONFIG_NET_NATIVE_IPV4`, and Kconfig
refuses it beside `CONFIG_CRUX_NETWORK_SETTINGS_NO_APPLY` and `CONFIG_NET_IPV4_AUTO`, which would add a second address. A
product may still write its own port instead. It uses only the public IPv4 calls and structures of Zephyr's
`<zephyr/net/net_if.h>` (read at v4.5.0, the pinned version) on `net_if_get_default()`, and no public header names a Zephyr
type.

| Function | What it does |
| --- | --- |
| `apply` | Stops DHCPv4 when the image has it, and clears the gateway. Removes every IPv4 address, link-local ones too. Adds the address as `NET_ADDR_MANUAL` with no lifetime, sets its netmask from the prefix length, reads the netmask back from the new address, and sets the gateway, or leaves 0.0.0.0 when there is none. Returns false when there is no default interface, when an address is still offered after its removal, when the add fails, or when the new address does not have the netmask. |
| `running` | The first preferred IPv4 address, a link-local one only when there is no other, the prefix length of its netmask, and the gateway, read in one pass with the interface lock held. False when there is no preferred address, or the netmask is not contiguous. |

With `CONFIG_CRUX_NETWORK_SETTINGS_DHCP` the same file implements the DHCP port:

| Function | What it does |
| --- | --- |
| `dhcp_start` | Clears the gateway, removes every IPv4 address and starts Zephyr's DHCPv4 client. Returns false, with no client running, when there is no default interface, when an address stays, or when the client refuses. |
| `dhcp_stop` | Stops the client and leaves every static address and the gateway. |
| `dhcp_lease` | Reads the client's state and lease from the interface, as Zephyr's shell does, and the address through `running`. |

The option needs `CONFIG_NET_DHCPV4`. It turns `CONFIG_NET_DHCPV4_OPTION_NTP_SERVER` and `CONFIG_NET_DHCPV4_OPTION_DNS_ADDRESS`
off and gives the interface two places for addresses, because a connection keeps the place of an address that a new lease
replaces. The build refuses an image that sets any of them otherwise.

When `apply` returns false after a failed add or netmask, DHCPv4 is stopped, the gateway is 0.0.0.0 and the interface offers
no IPv4 address for new connections, so the boot's second call, with the defaults, starts from that state. With no default
interface, nothing changes. An address that a connection still holds stops being offered once removed, and Zephyr frees it
when the last holder lets go. Until then it keeps its slot. A call that applies that same address offers it again and succeeds; a call that applies another address can fail, so both calls can fail and leave the device with no address. The
composition therefore calls `crux_network_settings_boot()` before anything opens a connection.

`apply` also returns false when an address is still offered after the removal. At v4.5.0 `net_if_ipv4_addr_rm()` stops
offering every address it finds, so this needs other code that adds addresses to the interface at the same time. That
address then stays, and the composition must not run such code during boot. The same holds for the clean-up after a failed netmask.

Limits:

- It owns the IPv4 configuration of the default interface. The image's own static address (`CONFIG_NET_CONFIG_SETTINGS`)
  is removed at boot, so the composition's defaults replace it. An image with more than one interface gets the settings
  on the default one only.
- With `CONFIG_NET_IPV4_ACD`, a new address is tentative until conflict detection ends, and `running` reads none until then.
  If detection finds a conflict, Zephyr removes the address after `apply` has returned true: the boot report still reads
  applied, the defaults are not applied, and the device has no IPv4 address until a restart without the conflict, or
  `network recover` on the serial console and a restart.
- `running` reads the netmask and gateway from Zephyr's `struct net_if_ipv4` inside `net_if_ipv4_addr_foreach()`, which holds
  the interface lock. That structure is public, but Zephyr documents no rule that the callback's address lies in it; if a
  later Zephyr version changes that, `running` reads false and `apply` returns false for every set, so the device has no
  address. Run the `native_sim` suite at each Zephyr upgrade.

`tests/network_settings/zephyr` has eight cases for the `native_sim` loopback interface, which is the image's default. They
include a saved link-local address, an add that fails because held addresses fill both slots, and a netmask that Zephyr
gives to a held address in the same subnet, each followed by the fallback to the defaults, which the netmask case also
applies while the old address is still held. CI runs the suite as `network-settings-native`. `tests/framework/network_dhcp`
runs the DHCP port, with the framework's scenarios. No board has run the port.

### What the product owns

| Item | How |
| --- | --- |
| The apply port | The product selects `CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR`, or implements both functions of `<crux/network_settings_apply_port.h>` in its adapter code. Until it does either, it selects `CONFIG_CRUX_NETWORK_SETTINGS_NO_APPLY` (`components/network_settings/src/network_settings_no_apply.c`). |
| Interface and IPv4 events | Crux has none: `crux_netif` observes and offers no subscription ([networking contract](networking-contract.md#primary-network-interface-observation)). The product subscribes to Zephyr `net_mgmt` events, such as interface up and down and IPv4 address added and removed, in its adapter code, which the [native-interface policy](native-interface-policy.md#three-layers-and-ports-adr-0001) allows to use Zephyr directly. |
| Recovery after a bad change | `network recover` on the serial console ([Recovery](#recovery)), and the boot's fallback to the defaults when the saved set fails a check or the port refuses it ([Boot](#boot)). |

**Not covered:** a change that applies cleanly but leaves the device unreachable, such as a wrong gateway inside the subnet or a valid
address on the wrong network. The rules and the port accept it, the boot reports `SAVED`, and only `network recover` on the serial
console, or service access, undoes it.

## Tests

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

## Results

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

## Decisions taken without an answer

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

## Acceptance criteria

| Criterion of #213 | Where |
| --- | --- |
| The service decides and specifies the checks of the client | [Rules](#rules), the vectors, `NetworkSettings.validation`, and the vectors test in Node.js |
| Host cases: permission, invalid values, save failure, a mixed set after an interrupted save, fallback, recovery | `NetworkSettings.service`, `.power_loss`, `.foreign_save`, `.boot`, `.cli`, and the web suites |
| The limits are declared | [Limits](#limits) |
| `crux_netif` read-only, no native type in the public header | Unchanged, and `check-native-interfaces.py` |
| Saving on the target, and what a composition without a provider does | [Saving on the target](#saving-on-the-target) |
| Applying saved values on RT1060-EVKB shown with separately approved physical evidence | **Not met here.** No hardware was operated. |

## What is not verified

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
