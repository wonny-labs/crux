# One `native_sim` image with HTTPS, the command line over SSH and SFTP

Reader: a developer who composes SSH beside HTTPS, or who wants to try the management channels.
Purpose: the reference for `tests/native/management_ssh`, the image that runs the wolfSSH provider beside HTTPS, on the Wolf profile or [on Mbed TLS](#the-image-on-mbed-tls).

In short:

- `CONFIG_CRUX_SSH` and a call to `crux_ssh_wolf_settings()` select SSH, on the Wolf profile or, Experimental, on Mbed TLS with wolfCrypt for SSH ([ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)). The sections below describe the Wolf profile unless they say otherwise.
- Web and SSH share one session table: with SSH at four connections, three network slots are left for the web.
- It is a test composition: test entropy, a test certificate and a host key in test form. This image is not a product composition. For a product, the framework starts SSH and SFTP in the two SSH variants of the [application template](../templates/product/README.md#serve-ssh-and-sftp); its variant `web_ssh` has HTTPS too, on Mbed TLS.
- Every result on this page is from `native_sim`. The SSH and SFTP code also ran in the [template board run](component-readiness.md#template-board-run), which this page does not cover. This page authorises no hardware operation.
- Control jitter, the sizing of the web defaults and physical evidence are open ([Issue #197](https://github.com/wonny-labs/crux/issues/197)): see [What was not verified](#what-was-not-verified).

[Real here means](psa-crypto-design.md#what-real-means-on-native_sim) that the protocols and algorithms run for real, not that any secret is safe.
Run results are in the [SSH validation record](ssh-validation.md). To run it, see [Try it yourself](#try-it-yourself).

## What is built, faked and untested

| Item | State | Evidence level |
| --- | --- | --- |
| `CONFIG_CRUX_SSH`, with `CONFIG_CRUX_SSH_CLI` and `CONFIG_CRUX_SSH_SFTP`, and the sizes of the provider as Kconfig symbols | **Built**, `zephyr/Kconfig`, read by `wolf_ssh_settings.cmake` | The integrated image; Kconfig loads unchanged in a workspace with no wolfSSH |
| One image with web, sessions, status, configuration, CLI, events, file service, TLS certificate, network settings **and** SSH CLI **and** SFTP | **Built**, `tests/native/management_ssh`, from `management_services` plus `composition/ssh.cmake` | `native_sim`, Wolf profile: [results](#results) |
| wolfSSH 1.6.0 and wolfSSL 5.9.4 beside the TLS socket backend and wolfPSA, in one image | **Built, unedited.** Not built yet with the current pin, [wolfSSL 5.9.6](dependency-review-wolfssl-5.9.6.md) | `native_sim` |
| Access core and PSA providers | **Real**, shared by both listeners, as in the services image | Image check reads each from its source |
| Command line and SFTP entry points | **Real**: `crux_ssh_cli.c` and `crux_ssh_sftp.c` on the real CLI core and the real file service on FatFs | `native_sim` |
| Host key | **Real store, test form.** The credential store generates it from test entropy at the first boot and keeps it on the disk. `crux_ssh_start()` loads it and wipes its copy once the provider holds its own. | `native_sim`, [guards](#the-test-image-declaration) |
| Entropy | **Test-only**, `fake_entropy_native_sim`, refused outside a declared test image | `native_sim` |
| Listener certificate | **The declared test certificate**, whose key is unprotected | `native_sim` |
| First account, and a public key for two accounts | **Declared test steps**: provisioned by the image, the key from `-testargs key=` | `native_sim` |
| Network path | The host's TCP through the socket offload. **No TAP interface**, so no host privilege is needed. | `native_sim` |
| Commands over SSH | The built-in commands (`help`, `logout`, `passwd`, the `account` commands) and what the services register. No test command. | `native_sim` |
| A product composition or a product host key store in this image, a board | **Not built** | |
| This image on RT1060-EVKB | **Not built.** The SSH and SFTP code ran in the [template board run](component-readiness.md#template-board-run) (login, SFTP). | |

## Structure

```mermaid
flowchart TB
    subgraph clients["Clients on the host"]
        ssh["OpenSSH ssh and sftp"]
        curl["curl and a browser"]
    end
    subgraph image["tests/native/management_ssh, one native_sim process"]
        main["services main.c, started with CRUX_NATIVE_MANAGEMENT_SSH"]
        subgraph sshpart["composition/ssh.cmake, CONFIG_CRUX_SSH"]
            provider["wolfSSH provider: listener and up to 4 workers"]
            entries["Entry points: access adapter, CLI over SSH, SFTP"]
            hostkey["Host key: from the store, test form"]
        end
        subgraph webpart["composition/services.cmake"]
            web["HTTPS adapter, one server thread"]
            routes["Session, status, config, network routes"]
        end
        subgraph shared["Shared by both listeners"]
            access["crux_access: one session table, one delay table"]
            cli["CLI core"]
            files["File service, area files, on FatFs"]
            store["Credential store, PSA port"]
            events["Security events"]
        end
        psa["wolfPSA over one wolfCrypt: wolfSSL TLS, wolfSSH, PSA ports"]
    end
    ssh -->|"2222"| provider
    curl -->|"18242, TLS 1.3"| web
    provider --> entries
    entries --> access
    entries -->|"shell, exec"| cli
    entries -->|"SFTP"| files
    hostkey --> store
    provider --> hostkey
    web --> routes --> access
    cli --> access
    files --> access
    access --> store
    access & files & cli --> events
    store & access --> psa
    web --> psa
    provider --> psa
```

### Boot order

```mermaid
sequenceDiagram
    participant M as main.c
    participant C as composition.cmake part
    participant S as services part
    participant H as ssh part
    M->>C: start: events, Time, disk, store, Access, Configuration
    M->>M: first account, viewer and guest
    M->>S: services start: certificate, network, file service, CLI core, sessions, routes, HTTPS listener
    M->>H: add_keys: the public key from -testargs to admin and viewer1
    M->>H: ssh_start: host key from the store, CLI provider, listener
    H-->>M: SSH-HOST-KEY SHA256:..., then SSH_READY 2222
    M->>M: the services' own cases, with SSH running
    M->>M: end the cases' three sessions, so that no test session holds a slot
    M-->>M: CRUX_SERVICES_READY 18242, then SSH-MEASURE lines
```

## Selecting SSH: the Kconfig symbols

SSH has one composition interface, `crux::ssh_zephyr` with `<crux/ssh_zephyr.h>` ([the SSH start](composition-interfaces.md#the-ssh-start)). The provider interface stays private, and `check-ssh-boundaries.py` checks that. **Selection is a Kconfig symbol.** With `CONFIG_CRUX_SSH` the module refuses what no composition could make work, and calls `crux_ssh_wolf_settings()` at the end of the application's directory. This image calls that function itself, because it sets test hooks on the targets, and the module's call then returns at once. The function reads the selectors and the three provider sizes below: `CONFIG_CRUX_SSH`, `_CLI`, `_SFTP`, and `_WORKER_STACK_BYTES`, `_LISTENER_STACK_BYTES` and `_WINDOW_BYTES`. `crux_ssh_start()` reads the port, the listen address, the connection limit, the attempts and the timeouts.

| Symbol | Default | What it does |
| --- | --- | --- |
| `CONFIG_CRUX_SSH` | off | Depends on `CRUX_MODULE`, `NETWORKING`, `NET_IPV4`, `NET_SOCKETS`, `MULTITHREADING` and `WOLFSSH`. The module then refuses a missing `crux_wolfssh_settings.h`, and Mbed TLS unless the image meets [ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md), at configuration. |
| `CONFIG_CRUX_SSH_CLI` | on, with SSH | Links the real CLI entry points. The composition then links the CLI core. Off: every shell and `exec` is refused with 255. |
| `CONFIG_CRUX_SSH_SFTP` | on, with SSH | Links the real SFTP entry points and the wolfSSH file port. The composition then links the file service. Off: SFTP is refused. |
| `CONFIG_CRUX_SSH_PORT` | 22 | Read by `crux_ssh_start()`. This image sets 2222. |
| `CONFIG_CRUX_SSH_MAX_CONNECTIONS` | 4, range 1 to 4 | Connections at once, authenticated or not. 4 is the provider's compile-time bound. |
| `CONFIG_CRUX_SSH_MAX_AUTH_ATTEMPTS`, `_AUTH_TIMEOUT_MS`, `_IO_TIMEOUT_MS` | 3, 30000, 200 | Read by `crux_ssh_start()`. This image sets the timeout to 10000. |
| `CONFIG_CRUX_SSH_WORKER_STACK_BYTES`, `_LISTENER_STACK_BYTES`, `_WINDOW_BYTES` | 16384, 4096, 16384 | Become the provider's `CRUX_SSH_WOLF_*` settings, the same numbers as its defaults. |

```mermaid
flowchart LR
    prj["prj.conf: CONFIG_CRUX_SSH=y<br/>+ wolf-ssh.conf"]
    kconfig["zephyr/Kconfig"]
    module["zephyr/CMakeLists.txt<br/>refuses two TLS stacks, no wolfSSH, wrong settings file"]
    compose["ssh.cmake: crux_native_management_compose_ssh()<br/>refuses a build that is not a declared test image"]
    settings["wolf_ssh_settings.cmake<br/>crux_ssh_wolf_settings()"]
    objects["crux_ssh_entries, crux_ssh_sftp_port, crux_ssh_wolf_provider<br/>-Werror, Crux code only"]
    prj --> kconfig --> module --> compose --> settings --> objects
```

Existing images that call `crux_ssh_wolf_settings()` with their own variables, such as `tests/zephyr/ssh_provider`, set no `CONFIG_CRUX_SSH`
and are unchanged.

**An unsatisfied dependency only warns in Zephyr**, so `CONFIG_CRUX_SSH=y` in a workspace without wolfSSH becomes `n` with a warning, and
a build would go on with no SSH. The first configuration of this image did exactly that, on `NET_TCP`, which an image on offloaded sockets
does not set. The composition therefore stops with `CONFIG_CRUX_SSH is not selected`. That is [decision 2](#decisions-for-review).

## What a consumer uses, and what is test-only

A platform composition, its board and project configuration, its provider selection and its linkage, belongs to the product and not to a Crux
component. Crux therefore gives the parts a composition reuses, in the Zephyr layer, and this image is **one thin test composition** that calls them, as
`tests/native/management_services` does.

| Part | Who uses it | Where |
| --- | --- | --- |
| The Kconfig symbols above | A composition sets them in its configuration | `zephyr/Kconfig` |
| `crux_ssh_wolf_settings()` | The module calls it for an image with `CONFIG_CRUX_SSH`. A composition may call it earlier, after `find_package(Zephyr)`. It reads the selectors and the three provider sizes, builds the entry points, the file port and the provider with the wolfSSH settings, and keeps wolfSSH's own warnings out of an application built with `-Werror`. | `components/ssh/ports/zephyr/wolf_ssh_settings.cmake` |
| `crux_ssh_start()`, `crux_ssh_stop()` and `crux_ssh_host_key_fingerprint()` of `<crux/ssh_zephyr.h>` | The composition's own C code, to start and stop the server and to print the fingerprint. The provider interface stays private. | `components/ssh/ports/zephyr` |
| `crux_ssh_host_key_load()` and `_clear()` | `crux_ssh_start()`, to load the host key from the credential store. Private. | `components/ssh/access/crux_ssh_host_key.c` |
| The CLI core, a provider of its event port, the file service and Access | The composition links them: the symbols above only select the entry points | the components |
| **Test-only:** `ssh.cmake`, `crux_native_management_ssh.c`, the test host key and its guards, the services `main.c` hook, the accounts and the key from `-testargs`, the driver and the script | This image alone | `tests/native/management_composition`, `tests/native/management_ssh`, `scripts/test-ssh-integrated.sh` |

Everything product-shaped is a named hook or an owner decision, and none is built here: **the first account** (a declared test step), **a frontend** (the image serves the services image's one-page folder, with no login),
**the TLS certificate** (the declared test certificate, as in the existing images), **which interface a listener binds**, and **the session sizes**.

## The test image declaration

The image declares itself a `native_sim` test image with `CRUX_NATIVE_MANAGEMENT_TEST_IMAGE`, as the services image does for its test
entropy. The host key is in test form: the store generates it from test entropy, so it protects nothing. `crux_ssh_start()` wipes its copy once the provider holds its own. Because the key comes from test entropy, a tripwire refuses
the form in any other build, at three levels:

| Level | Refuses | Where | Shown by |
| --- | --- | --- | --- |
| CMake | A board; native_sim that is not a declared test image; a test random generator; Mbed TLS outside ADR-0034; no `CONFIG_CRUX_SSH`; CLI or SFTP not selected | `composition/ssh.cmake` | `check_ssh_guard.py`, in CMake script mode |
| C | The same two conditions at compilation: not `native_sim` and test image, and a test random generator | `composition/ssh_test_host_key_guard.h`, which `crux_native_management_ssh.c` includes before anything of Zephyr's or the stack's | `check_ssh_guard.py` compiles the header, and the source, with each setting |
| Configuration | Mbed TLS beside wolfSSL's TLS, and an image that does not select SSH | `zephyr/CMakeLists.txt`, `ssh.cmake` | `scripts/test-ssh-integrated.sh build` configures with each |

`check_ssh_guard.py` needs only `cmake` and `cc`, so it runs on any host.

**This declaration is for `native_sim` only and was not changed for a board.** A second, distinct declaration, `CRUX_MANAGEMENT_BENCH_IMAGE`, covers the integrated image on the
RT1060-EVKB rev B bench, with its own guards at the same three levels and its own host script, and no native image can set it. It lives in
`tests/zephyr/management_rt1060_compile` and is described in the [RT1060 report](rt1060-management-image-feasibility.md#stage-2-row-c1-the-bench-composition).

## What the tests run

`scripts/test-ssh-integrated.sh` builds the image on a patched copy of Zephyr (`prepare-wolf-tls-zephyr.sh`) and `driver.py` runs it. The
clients are OpenSSH 9.6 `ssh` and `sftp`, and `curl` against the declared test certificate. It reuses the image and client helpers of
`tests/zephyr/ssh_provider/openssh_test.py` and the constants of the services driver.

| Case | What it shows |
| --- | --- |
| `case_boot` | The 17 cases that the services image prints pass **with SSH running**, and the printed host key fingerprint is what `ssh-keyscan` and `ssh-keygen -l` report |
| `case_ssh_cli` | Ed25519 key login of `admin`: `help`, `account list` showing the accounts of the image's own cases, `logout`. The viewer's `account list` exits 127, and so does the administrator's `network recover`, which is serial only. Unknown command 127. An unlisted Ed25519, an ECDSA and an RSA key are refused. A shell, a password login and a wrong password. |
| `case_sftp` | `sftp` upload of 3,000 and 60,000 bytes and download with identical SHA-256. A file that the **file service API** wrote is read by SFTP, so one file area is behind both. The viewer reads and cannot write. Remove. |
| `case_https` | `curl`: the two-request login, `session/me`, `status` with 20 items whose security event count **rises after SSH logins**, a configuration update that reads back, the missing CSRF token 403, no cookie 401, a wrong password, logout, the packaged one-page folder |
| `case_ports` | The process holds exactly the two declared listening sockets, read from `/proc` |
| `case_sessions_across_channels` | An account's fourth session ends its oldest, **whichever channel opened it**: a web login ended an SSH shell |
| `case_slots_with_both_busy` | Four SSH shells, then three web logins, then an eighth session refused, and one shell leaving frees the slot: [below](#session-limits-when-both-listeners-are-busy) |
| `case_silent_clients` | A silent client on one listener against a user of the other, and on every SSH slot against an SSH user: refused at the same address, and let in from another |
| `case_load_on_every_listener` | SFTP transfers, CLI commands and HTTPS calls at once |
| `case_resource_use` | Heap, stack and socket figures, after an `ecdh-sha2-nistp256` login |
| `case_restart` | A second process on the same disk: the same host key, the same stored public key, HTTPS works |

## Results

`scripts/test-ssh-integrated.sh all` builds and runs the image and checks it with `scripts/check-composition-image.py --services --profile wolf`.
No workflow runs it. The observed results, wall times and sizes are in the [record](ssh-validation.md).
Wall times on `native_sim` are not a target's.

### Flash, RAM, stacks, sockets and heap

These are `native_sim` 64-bit figures. They rank choices and are not a Cortex-M7's.

- The image configures a 1 MiB arena, so that a run shows use and not a limit.
- Configured stacks: HTTP server 4,096 B, SSH workers 4 × 16,384 B, SSH listener 4,096 B, Crux threads 8 × 8,192 B.
- The process holds exactly two listening sockets, ports 2222 and 18242. `CONFIG_ZVFS_OPEN_MAX` is 48.
- The SSH worker stack stays an open question for a target: see [resource use](ssh-wolf-provider.md#resource-use).
- RT1060-EVKB Flash and RAM for this image are not measured.

The measured values are in the [record](ssh-validation.md).

### Session limits when both listeners are busy

```mermaid
flowchart LR
    subgraph table["crux_access session table: 8 slots"]
        s0["slot 0: serial only"]
        net["slots 1 to 7: network, SSH and web together"]
    end
    ssh["SSH: up to 4 connections, one session each"] --> net
    web["Web: logins, until logout or the idle limit"] --> net
    cap["Per account: 3 sessions, the oldest ends"] --> net
    net -->|"no slot"| busy["web: 503 busy<br/>SSH: login refused"]
```

| Limit | Value | Shared | Observed |
| --- | --- | --- | --- |
| Network session slots | **7**: `CRUX_ACCESS_SESSION_MAX` 8, and slot 0 is reserved for serial | **Both channels** | Four SSH shells and three web logins fill them. The eighth session, on either channel, is refused: the web answers `503 {"code":"busy"}`. A freed SSH slot is the web's again. |
| Sessions per account | 3, `CRUX_ACCESS_SESSIONS_PER_ACCOUNT` | **Both channels** | Three SSH shells of one account, then a web login of it: the oldest, an SSH shell, ended and the two newer stayed |
| SSH connections | 4, `CONFIG_CRUX_SSH_MAX_CONNECTIONS` | SSH only | A fifth client reads "too many connections" at once, while the four are sessions |
| Web session table | 8, `CRUX_WEB_SESSION_MAX` | Web only | Not reached: the core's table is smaller |
| HTTPS clients | 3, `CONFIG_HTTP_SERVER_MAX_CLIENTS` | Web only | |

**What this means.** With SSH at four connections, **three slots are left for the web**, and an abandoned web session, a browser tab
closed with no logout, holds its slot until the idle limit, 15 minutes in the reference policy, while an SSH slot is free when the
client leaves. The services image's own `main.c` holds three test sessions for the life of its cases. In this image they end before it reports
ready, so a client finds the slots that a deployment would have. Sizing `CRUX_ACCESS_SESSION_MAX`, `CONFIG_CRUX_SSH_MAX_CONNECTIONS` and the idle limit together is
[decision 5](#decisions-for-review).

### Interference between the listeners

| Situation | Effect |
| --- | --- |
| Load on every listener at once | No failure or starvation seen. Simulated CPU work takes no time, so this says nothing about contention for a CPU. |
| Silent clients hold every SSH slot | HTTPS is not affected. One of them makes [room for a new client](ssh-wolf-provider.md#room-for-a-new-client), within the limits given there. |
| Silent clients on the HTTPS port | SSH is not affected. Each silent TLS client costs the web server thread its 2 s handshake limit. |
| Failed SSH logins, then a web login from the same address | The web login succeeds, though both use one delay table |
| A web login when the session table is full | `503 busy`: the slots are shared |
| A web login when the account has three SSH shells | The oldest SSH shell ends: the account cap is shared |

## The image on Mbed TLS

**Experimental** ([ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)). The same image on an unmodified Zephyr v4.5.0: Mbed TLS provides HTTPS and PSA Crypto, and wolfSSH uses wolfCrypt. It needs the west group `crux-secure-management`, and no default workflow runs it; the manual [wolf suites](ci.md#wolf-suites) do.

```bash
scripts/test-ssh-mbedtls.sh
```

| Part | What it shows on `native_sim` |
| --- | --- |
| `image` | One TLS stack, no wolfPSA symbol, constant-time AES for SSH in the final `.config`, and Mbed TLS, TF-PSA-Crypto, wolfSSL and wolfSSH in the software bill of materials |
| `run` | The cases of [the table above](#what-the-tests-run), and TLS handshakes, web logins, SSH key logins and SSH password logins at once |
| `provider` | The conformance and OpenSSH cases of [the wolfSSH provider](ssh-wolf-provider.md) |
| `stored` | A P-256 host key is created once and kept over a restart. An Ed25519 host key that the Wolf profile stored still serves. |
| `entropy` | An entropy device that fails at the start leaves no host key and no server. One that fails later stops a new key and a signature at the next reseed. The control, with Zephyr's own entropy source, signs and makes a key after the failed reseed. |
| `identity` | With the framework, a missing device identity leaves HTTPS and SSH off |

**Sizes.** These are `native_sim` 64-bit figures of this test image. [The template's variant](../templates/product/README.md#https-and-ssh-in-one-image) has the sizes for a product to start from; `scripts/test-template-web-ssh.sh` measured it at 16 key slots, 107,384 B and 92,296 B. A product measures its own.

| Resource | Peak | Configured |
| --- | --- | --- |
| Key slots of the PSA core, `CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT` | 16, with three TLS connections | 24. Zephyr's default of 16 leaves none free, so raise it. |
| Heap of Mbed TLS, `CONFIG_MBEDTLS_HEAP_SIZE` | 108,128 B | 120,000 B |
| Heap of wolfSSH and wolfCrypt | 92,272 B | 1 MiB arena |
| Stack of an SSH worker | 5,192 B | 16,384 B |
| Packets for receiving and sending | 23 and 1 | 192 and 32 |
| Packet buffers of 128 B for receiving and sending | 121 and 135 | 1,024 and 768 |

**Limits.**

- The packet figures come from the part `pools`, which is not in the default run: Zephyr's own TCP with a window of 5,840 B on a TAP interface, with three HTTPS clients, one SSH client and two SFTP clients. Simulated CPU work takes no time, so a board can hold packets longer and use more.
- `native_sim` switches threads only where one waits. The load shows that the calls work interleaved, not that a race inside a call is absent.
- AES in HTTPS and in the credential store is table-based, so its timing can depend on the key. That is accepted only while the profile is Experimental ([X4](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md#decision)).
- Remote syslog cannot be in this image: the build refuses it.

## Try it yourself

In the Dev Container, from the root of this repository. It needs the optional stacks: `west config manifest.group-filter -- +crux-secure-management
&& west update`, and the `fatfs` module. Nothing here touches a board.

**1. Build the image**, which takes a while under emulation. It also runs the two configuration controls.

```bash
scripts/test-ssh-integrated.sh build
```

**2. Start it** in one terminal, and leave it running. The key is the public key that the image gives to `admin` and `viewer1`.

```bash
mkdir -p build/ssh-demo && ssh-keygen -q -t ed25519 -N '' -f build/ssh-demo/key
build/ssh-integrated/build/zephyr/zephyr.exe --flash=build/ssh-demo/disk.bin --seed=1 \
  -testargs key=$(python3 -c "import base64,sys; print(base64.b64decode(open(sys.argv[1]).read().split()[1]).hex())" build/ssh-demo/key.pub)
```

It prints `SSH-HOST-KEY SHA256:...`, 17 `CASE ... ok` lines, `SSH_READY 2222` and `CRUX_SERVICES_READY 18242`. The accounts are `admin`
with the password `composition test password`, `viewer1` and `guest1` with `a password changed at first login`. They are declared test
accounts of a test image.

**3. The command line over SSH**, in a second terminal. A shell shows the prompt `> `. Try `help`, `account list`, then `logout`.

```bash
ssh -p 2222 -i build/ssh-demo/key -o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new -o UserKnownHostsFile=build/ssh-demo/known_hosts admin@127.0.0.1
```

One command, with no shell, and the viewer, who is not allowed `account list`: its exit status is 127.

```bash
ssh -p 2222 -i build/ssh-demo/key -o IdentitiesOnly=yes -o UserKnownHostsFile=build/ssh-demo/known_hosts admin@127.0.0.1 account list
ssh -p 2222 -i build/ssh-demo/key -o IdentitiesOnly=yes -o UserKnownHostsFile=build/ssh-demo/known_hosts viewer1@127.0.0.1 account list; echo "exit $?"
```

**4. SFTP.** The only area is `files`, the root lists it.

```bash
echo "hello from the host" > build/ssh-demo/hello.txt
sftp -P 2222 -i build/ssh-demo/key -o IdentitiesOnly=yes -o UserKnownHostsFile=build/ssh-demo/known_hosts -b - admin@127.0.0.1 <<'EOF'
ls /
put build/ssh-demo/hello.txt /files/hello.txt
ls -l /files
get /files/hello.txt build/ssh-demo/hello.down
EOF
diff build/ssh-demo/hello.txt build/ssh-demo/hello.down && echo "identical"
```

**5. HTTPS with `curl`**: the two-request login, then two calls. The certificate is the declared test certificate, whose key is unprotected.

```bash
CURL="curl -sS --cacert build/ssh-integrated/build/tls_test_credentials/test-server.crt --resolve localhost:18242:127.0.0.1 -b build/ssh-demo/jar -c build/ssh-demo/jar"
ID=$($CURL -H 'Origin: https://localhost:18242' -H 'Content-Type: application/json' -d '{"user":"admin","password":"composition test password"}' https://localhost:18242/api/v1/session | python3 -c 'import sys,json; print(json.load(sys.stdin)["id"])')
for i in 1 2 3 4 5; do R=$($CURL -H 'X-Crux-Request: 1' https://localhost:18242/api/v1/session/attempt/$ID); echo "$R"; case "$R" in *pending*) sleep 1 ;; *) break ;; esac; done
$CURL https://localhost:18242/api/v1/session/me; echo
$CURL https://localhost:18242/api/v1/status | python3 -m json.tool | head -20
```

**6. A browser.** Open `https://localhost:18242/`. It shows the services image's one-page folder, which proves the TLS listener and the packaged folder
and has no login: the management API is for `curl`, as in step 5, and a product brings its own frontend. The certificate is self-signed, so
the browser warns: continue, or import `build/ssh-integrated/build/tls_test_credentials/test-server.crt`, which the build generated. In a Dev Container the port must be
forwarded to the machine that runs the browser, which VS Code does for a port that a process listens on, and the Ports panel can do by hand for 18242 and 2222.

The driver fetches this page with `curl`. No browser result is shown for this step. Changing what your machine trusts is your own decision.

The driver's `case_sessions_across_channels` shows the account cap across channels: with three `ssh` shells of `admin` open, one web login of `admin` ends the oldest shell. This sentence is a description of that case and is not a step to run here.

**7. Stop it** with Ctrl-C in the first terminal. Starting it again on the same `disk.bin` gives the same host key and the same accounts.

## Other findings

| Finding | Effect |
| --- | --- |
| `composition.cmake` builds `app` with `-Werror`, and the wolfSSH module adds its sources to `app` | Without help the build stops on wolfSSH's own unused parameters. `crux_ssh_wolf_settings()` gives those files `-Wno-error` under `CONFIG_CRUX_SSH`: [decision 3](#decisions-for-review) |
| An unsatisfied Kconfig dependency only warns | `CONFIG_CRUX_SSH=y` with a missing dependency falls to `n`, so the composition checks the symbol: [decision 2](#decisions-for-review) |
| The SSH listener binds every IPv4 address, and the HTTPS listener the IPv6 any address, which is dual-stack, so that IPv4 reaches it too (read from `/proc/net/tcp` and `tcp6`) | On a device both would answer on every interface. Which interface a management listener may use is a product choice that no setting here makes. A check of the declared listeners on a device needs the device and its addresses. A composition can ask for one address: `CONFIG_CRUX_SSH_BIND_ADDRESS` and `CONFIG_CRUX_WEB_BIND_ADDRESS`, both empty here, so this image is unchanged. |
| With `CONFIG_MBEDTLS=y`, the `mbedtls` module's own CMake fails first when `tf-psa-crypto` is not on the module path | The Mbed control then stops for the module's reason and not ours, so the script puts both in the module list, as a west workspace with the group does |
| With one `-seed`, every blank disk generates the same host key | See [the provider's findings](ssh-wolf-provider.md#findings). The demonstration uses one seed. |
| An abandoned web session holds a shared slot until its idle limit | [Session limits](#session-limits-when-both-listeners-are-busy) |

## Decisions for review

These were taken without the owner, and apply until the owner changes them.
Their reasons are in the [record](ssh-validation.md).

| # | Decision |
| --- | --- |
| 1 | The symbols of [the table above](#selecting-ssh-the-kconfig-symbols), and `CONFIG_CRUX_SSH` as the selector, with no `crux::ssh` target. These are public configuration names, which `CONTRIBUTING.md` says to review. |
| 2 | `CONFIG_CRUX_SSH` depends on `NET_SOCKETS`, not `NET_TCP`, and the composition stops when the symbol dropped out |
| 3 | The wolfSSH sources keep their own warnings, with `-Wno-error` on those files only, set by `crux_ssh_wolf_settings()` when `CONFIG_CRUX_SSH` is on |
| 4 | The image is a declared test image, and the host key is in test form with three guards |
| 5 | The shared Access table keeps its default of 7 network slots. **Open owner decision**: `CRUX_ACCESS_SESSION_MAX`, `CONFIG_CRUX_SSH_MAX_CONNECTIONS`, the idle limit, and whether an abandoned web session should end sooner than 15 minutes |
| 6 | The file service's area in this image (`CRUX_NATIVE_MANAGEMENT_SSH`) allows managed and direct writes, 64 KiB a file, 256 KiB an area, 16 entries and `.filepart` |
| 7 | The image ends the cases' three test sessions before it reports ready |
| 8 | **This table is about the Wolf profile.** [The image on Mbed TLS](#the-image-on-mbed-tls) has limits of its own. |
| 9 | No workflow runs `scripts/test-ssh-integrated.sh`, because `check-ssh-boundaries.py` keeps wolfSSH out of default CI. **Open owner decision**: whether and how to wire it into a workflow with the secure management group |

**Other open owner decisions:**

| Decision | Why it is open |
| --- | --- |
| Showing the host key fingerprint to a user with `access.manage`, and replacing the key | The `device fingerprint` command of the CLI contract is not built, and nothing calls `crux_credential_key_replace()` |

## What was not verified

| Item | Why |
| --- | --- |
| This image on a board: Flash, RAM and stack use on a Cortex-M7, handshake time, throughput | Not measured, as the image is `native_sim` only. Physical evidence needs its own approval. |
| **Control jitter with and without management load** | There is no control workload in this image. `native_sim` also gives CPU work no simulated time, so a jitter figure here would measure nothing. |
| The sizing of the web defaults against this image | Not done. The figures above show where SSH and the web meet, and do not size the web's client limit, inactivity timer, header capture, deadlines, stack or send timeout. |
| A port scan from outside | The listeners are read from `/proc`, for the process. A scan of a device's address needs a device. |
| Time slicing between SSH workers, the web thread and Crux threads | No CPU time is simulated. `CONFIG_TIMESLICING` and `CONFIG_TIMESLICE_SIZE` are as the provider requires. |
| A browser against this image, and the Preact and Angular examples against it | The one-page folder was fetched with `curl`. No browser was used, and `web/e2e` was not run against this image: it needs Node.js 24.24.0 and Chrome. |
| WinSCP, PuTTY, any client but OpenSSH 9.6 | OpenSSH is what the harnesses use |
| Real TAP networking in the Wolf profile, IPv6 | The offload reaches the host through loopback |
| Concurrent large transfers with CPU contention, a full file area, a full arena | Not walked in this image. The arena is walked only on [the provider's image](ssh-wolf-provider.md#resource-use). |
| `ssh-audit` and the algorithm audit | Not part of this image |
| The plain Mbed profile with SSH | Refused by design |
| Product composition, product host key, board support | Not built |
