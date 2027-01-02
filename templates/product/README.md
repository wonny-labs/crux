# Application template

This page is for a product team that starts a product on Crux. Copy this folder once, follow [Start a product](#start-a-product), and you have a product repository that builds and runs on `native_sim` and builds for the reference board.
The application is framework based: `app/` passes the product's descriptor to the framework, which is part of the Zephyr module `crux`. The copy imports Crux with west at a pinned commit, so a Crux fix reaches the product when it moves that pin.
A product that builds on Crux Core without the framework has no template of its own: [Choose a starting point](#choose-a-starting-point) compares the two.

The [Product Composition Guide](https://github.com/wonny-labs/crux/blob/main/docs/product-composition.md) (`docs/product-composition.md` in `crux`) explains the choices.
The links to `crux` on this page point at its `main` branch, which may be newer than the Crux revision that a copy pins in `west.yml`; read the page at that revision in the workspace's `crux` folder.

## Choose a starting point

Crux has two starting points for a product: this application template, and the [Core product sample](https://github.com/wonny-labs/crux/blob/main/samples/core_product/README.md) (`samples/core_product` in `crux`) for a product that uses Crux Core without the framework.

| | Application template | Core product sample |
| --- | --- | --- |
| Application example | `app/`: `main()` passes the product's descriptor to the framework, which starts the services | `common/` holds a plain C domain with one port; `zephyr/` is a Zephyr application that owns the threads and is the only caller of the domain. No framework |
| Own repository layout | Yes: the folder is copied once as the product repository ([What the copy holds](#what-the-copy-holds)) | No: it is a folder of `crux`, built from the root of the Crux repository |
| West manifest and pin | `west.yml` imports Crux's manifest, and `update-crux-pin.py` pins Crux by a full commit SHA | None: it builds in Crux's own west workspace |
| Steps to create the product repository | [Start a product](#start-a-product) | None |
| Board support | One application for every board, with board files for `native_sim` and the RT1060-EVKB; a new board needs the devicetree roles in [Boards](#boards) | Runs on `native_sim/native/64`. CI also builds it for the board under test (`scripts/test-product-template.sh`). It has no board files |

## What the copy holds

| File | Purpose |
| --- | --- |
| `west.yml` | The west manifest of the product repository: Crux, which holds the framework, with Zephyr and the modules through Crux's manifest, and comments for a product-only module and an override |
| `app/src/main.c` | `main()`, which passes the product's descriptor to the start function of `<crux/framework.h>` |
| `app/src/app.c`, `app/src/app.h` | The product's descriptor with its four entries (`init`, `start`, `stop`, `safe_state`): the place for the product's own work. `app.c` also has the product's [roles](#change-the-roles) |
| `app/prj.conf` | The configuration on every board: the framework's Kconfig symbol and the services |
| `app/prj_wolf_ssh.conf`, `app/boards/native_sim_native_64_wolf_ssh.conf`, `app/boards/mimxrt1060_evk_mimxrt1062_qspi_wolf_ssh.conf`, `.overlay` | The configuration on the Wolf profile, in place of `prj.conf` and the board files of `native_sim` and the RT1060-EVKB: SSH with the command line and SFTP, and no web management. See [Serve SSH and SFTP](#serve-ssh-and-sftp) |
| `app/prj_web_ssh.conf`, `app/boards/mimxrt1060_evk_mimxrt1062_qspi_web_ssh.conf`, `.overlay` | The configuration with web management, SSH and SFTP in one image (Experimental), in place of `prj.conf` and the board files of the RT1060-EVKB. `native_sim` keeps its board files. See [HTTPS and SSH in one image](#https-and-ssh-in-one-image) |
| `app/boards/native_sim_native_64.conf`, `.overlay` | The values of `native_sim`, for development and CI only |
| `app/boards/mimxrt1060_evk_mimxrt1062_qspi.conf`, `.overlay` | The values of the reference board, the RT1060-EVKB (`mimxrt1060_evk@B/mimxrt1062/qspi`) |
| `app/development.conf` | Options for development images only, added with `-DEXTRA_CONF_FILE=development.conf`: the serial command `test fault`. Never for a release |
| `app/sysbuild.conf`, `app/sysbuild/mcuboot.conf`, `.overlay` | The [signed build](#build-a-signed-image) with MCUboot on the reference board, read only by `west build --sysbuild` |
| `app/testcase.yaml` | The first test, a starting point for the product's own: Twister runs the application on `native_sim` and checks that `init` and `start` ran |
| `logging/log_sources.c` | The [log sources](https://github.com/wonny-labs/crux/blob/main/docs/logging-contract.md#product-log-sources) of the product's log tags, such as `app.product`. Add a line for each new tag: one without a line prints under `app.other`. They are part of the repository's Zephyr module, so a build outside its west workspace names the repository with `-DZEPHYR_EXTRA_MODULES=<path>` |
| `check_domain_includes.py` | The include check of the whole product repository (`--product`), described in [Check the whole product repository](#check-the-whole-product-repository) |
| `RELEASE.md` | A [release record](RELEASE.md) to copy for each release: dependency inventory, routes for modified upstreams, vendor kits, build environment, support period, release steps, bundle contents, revision and checks |
| `.gitignore` | Keeps `build/` out of the source tree that the build record hashes |
| `zephyr/module.yml`, `drivers/`, `dts/bindings/`, `boards/`, `tests/` | The driver kit: the repository as a Zephyr module with an example driver, its emulator and tests, and an example board. See [drivers/README.md](drivers/README.md) and [Writing a product driver](https://github.com/wonny-labs/crux/blob/main/docs/writing-a-product-driver.md) |

## Start a product

You need the tools of Crux's [Getting started](https://github.com/wonny-labs/crux/blob/main/docs/getting-started.md) page and a clone of `crux` at the commit to start from, in a folder named `crux`.

- **Where.** Make a new, empty folder, for example `~/products`, clone `crux` into it, and run the commands below in it.
  That folder must not be inside another west workspace: otherwise `west init` stops with "already initialized".
  So do not use the parent folder of a Crux development clone: the set-up of Crux makes that folder a west workspace.
  Unset `ZEPHYR_BASE` if it points into a west workspace: west also searches from it, and stops with "already initialized" when it does.
- **Not in the Dev Container.** In Crux's Dev Container, `/workspace` is Crux's own west workspace, so the product workspace cannot be under it.
  The container keeps only `/workspace` and its named volumes across a rebuild (`workspaceMount` and `mounts` in `.devcontainer/devcontainer.json` in `crux`): a product workspace anywhere else in the container, such as the home folder of the container's user, is lost when the container is rebuilt.
- **Where Crux comes from.** The copy's `west.yml` has the `crux` remote, whose `url-base` is `https://github.com/wonny-labs`, and west fetches Crux from `<url-base>/crux` (west v1.5.0, `west/manifest.py`).
  If your clone of `crux` comes from another server, set that `url-base` in `product-workspace/product-x/west.yml` to the address that holds the `crux` repository there, without `/crux`. Do it after the `cp` command and before `west update`.
  The commented `acme` remote in the same file shows the form.

```sh
mkdir product-workspace
cp -R crux/templates/product product-workspace/product-x
python3 crux/scripts/update-crux-pin.py --manifest product-workspace/product-x/west.yml --to "$(git -C crux rev-parse HEAD)"
cd product-workspace
git -C product-x init
git -C product-x add .
git -C product-x commit -m "feat: start product-x"
west init -l product-x
west update
```

The third command pins the copy before anything is built: it writes the full commit SHA of your clone as the revision of `crux` in `product-x/west.yml`. The first time, it also writes that SHA as `template-revision` under `self: userdata`, the record of the Crux commit that the copy was made from.
`west update` then fetches Crux, with its framework, at that commit, and Zephyr and the modules at the commits that Crux's own `west.yml` pins.

Check the pins, then build and run, from `product-workspace`:

```sh
west crux-pins
west build -b native_sim/native/64 -d product-x/build/native_sim product-x/app -t run
west build -b 'mimxrt1060_evk@B//qspi' -d product-x/build/evkb product-x/app -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
west twister -T product-x/app -p native_sim/native/64
```

`west crux-pins` compares the workspace with the revisions Crux pins, and fails on a difference with no declared reason.
On `native_sim` the log shows `<inf> app.product: init` and `<inf> app.product: start` after the framework's start-up steps; stop the program with Ctrl+C.
The build warns if the workspace uses another Zephyr release, and `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON` stops it.
To give the product another name, rename `product-x` in `west.yml` (`self: path`), in `zephyr/module.yml` and in the commands.

## Move the Crux pin

Run the same script with the new commit, then `west update`, or let the pin bot of [Keeping the Crux pin current](https://github.com/wonny-labs/crux/blob/main/docs/product-dependencies.md#keeping-the-crux-pin-current) do it:

```sh
python3 crux/scripts/update-crux-pin.py --manifest product-x/west.yml --to "$(git -C crux rev-parse HEAD)"
```

It moves the revision and keeps `template-revision`. Without `--to` it takes the head of `main` of the Crux remote.
Read the Crux commits between the two revisions first (`git -C crux log OLD..NEW`): an incompatible change carries a `BREAKING CHANGE:` footer with its upgrade steps.
If the devices run an image with the role `read-only` or with the directories `app`, `sftp`, `logs` and `crashes`, follow the [Migration notes](https://github.com/wonny-labs/crux/blob/main/docs/framework/capabilities.md#migration-notes) before the update.
For each release, copy `RELEASE.md` and fill it in. For a product that compiles vendor kits, its kit section follows [Vendor kits across repositories](https://github.com/wonny-labs/crux/blob/main/docs/vendor-kits.md) (`docs/vendor-kits.md` in `crux`).

## What reaches a copy

- The framework reaches the copy with Crux, when the product moves its pin.
- Later changes to this template folder never reach a copy. A copy has no Git link to `crux`, as a repository made from a GitHub template repository has none to its template.
- The copy depends on the framework only through `<crux/app.h>` and the other headers of `framework/include/`, the start function, the Kconfig symbol `CONFIG_CRUX_FRAMEWORK` and the build options. They are a framework interface ([ADR-0032](https://github.com/wonny-labs/crux/blob/main/docs/decisions/0032-one-repository-for-crux-and-its-framework.md#decisions) M4). Their tier is in the framework row of [Component readiness](https://github.com/wonny-labs/crux/blob/main/docs/component-readiness.md#readiness-table) (`docs/component-readiness.md` in `crux`), and what each tier lets change is in [ADR-0001 section 4.1](https://github.com/wonny-labs/crux/blob/main/docs/decisions/0001-application-boundary-and-api-stability.md#41-tiers).
- `template-revision` tells you which version of this folder to compare when you want to adopt a later template change by hand.

## Boards

The application is the same for every board: the board is the `-b` argument of `west build`, and `west config build.board <board>` sets a default for a workspace.
Put what one board needs in `app/boards/<board>.conf` and `app/boards/<board>.overlay`, where `<board>` is the board target with `/` replaced by `_` and without the revision, for example `native_sim_native_64` for `native_sim/native/64` and `mimxrt1060_evk_mimxrt1062_qspi` for `mimxrt1060_evk@B/mimxrt1062/qspi`. The build command above writes it as `mimxrt1060_evk@B//qspi`: a board with one SoC may leave the SoC out, and Zephyr fills it in (Zephyr "Board terminology"). Zephyr ignores a file under any other name, such as `native_sim.conf` (Zephyr `cmake/modules/extensions.cmake`, `zephyr_build_string()`). Keep `prj.conf` free of board values.
A new board needs the devicetree roles that the framework looks up: the aliases `crux-serial0` (console) and `crux-watchdog0` (watchdog), the `chosen` node `zephyr,log-uart` (logging) and the fstab node label `crux_framework_storage` (storage).
Kconfig in this repository depends on generic or `DT_HAS_<compatible>_ENABLED` symbols, as `drivers/sensor/example_temp/Kconfig` does, never on a board or SoC symbol.
The [porting guide](https://github.com/wonny-labs/crux/blob/main/docs/porting-to-a-new-board.md#board-neutral-conventions) (`docs/porting-to-a-new-board.md` in `crux`) lists the conventions with their Zephyr references.

## Serve SSH and SFTP

The default build has no SSH. Two build options add it, and each takes a whole configuration file in place of `prj.conf`:

| | `-DFILE_SUFFIX=web_ssh` | `-DFILE_SUFFIX=wolf_ssh` |
| --- | --- | --- |
| Choose it for | HTTPS web management, SSH and SFTP in one image | SSH and SFTP without web management |
| Configuration | `app/prj_web_ssh.conf` | `app/prj_wolf_ssh.conf` |
| Cryptography | Mbed TLS for HTTPS and the product, wolfCrypt for SSH ([ADR-0034](https://github.com/wonny-labs/crux/blob/main/docs/decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)) | Crux's Wolf profile |
| Wolf modules, GPL-3.0-or-later or commercial | wolfSSL, wolfSSH | wolfSSL, wolfSSH, wolfPSA |
| State | Experimental: not for a product that ships. Run on `native_sim`. It has no board build and no board run | A development configuration, run on the RT1060-EVKB ([readiness table](https://github.com/wonny-labs/crux/blob/main/docs/component-readiness.md#readiness-table)) |

With either one the framework starts the Crux SSH server after the serial command line, with the command line over SSH and an SFTP area named `update` (`CONFIG_CRUX_FRAMEWORK_SSH`).
[SSH and SFTP](https://github.com/wonny-labs/crux/blob/main/docs/framework/capabilities.md#ssh-and-sftp) says which role may do what, which commands an SSH session has, and the limits of the area; [Factory reset](https://github.com/wonny-labs/crux/blob/main/docs/framework/capabilities.md#factory-reset) says what a factory reset removes.

- **Licence.** wolfSSL, wolfPSA and wolfSSH are GPL-3.0-or-later or commercial. An image that links them is under GPL-3.0-or-later unless the product holds a commercial licence for each one that it links. Decide this before you ship.
- **Manifest.** Remove the Wolf modules of your option from `name-blocklist` in `west.yml`, then run `west update`. For `web_ssh`, leave `wolfpsa` blocked: that image never uses it.
- **Build.** `west build -b native_sim/native/64 -d product-x/build/ssh product-x/app -- -DFILE_SUFFIX=web_ssh`, or the same with `wolf_ssh`. Zephyr then takes `prj_<suffix>.conf` in place of `prj.conf`. With `wolf_ssh` it takes `prj_wolf_ssh.conf` and `boards/native_sim_native_64_wolf_ssh.conf` in place of `prj.conf` and `boards/native_sim_native_64.conf`, and keeps the board overlay. Do not use `-DCONF_FILE`: Zephyr then reads no board file.

### HTTPS and SSH in one image

This section is about `web_ssh`.

- **Sessions.** Web management and SSH share seven sessions, and one account holds at most three of them, over both. SSH takes up to four (`CONFIG_CRUX_SSH_MAX_CONNECTIONS`), so a web login can be refused as busy. [The session limits](https://github.com/wonny-labs/crux/blob/main/docs/ssh-integrated-image.md#session-limits-when-both-listeners-are-busy) have the details.
- **Host key.** The first start makes an ECDSA P-256 key, where `wolf_ssh` makes an Ed25519 key. A stored key of either kind is kept.
- **No remote syslog.** The build refuses `CONFIG_CRUX_SYSLOG` in this image.
- **Listen address.** SSH listens on every IPv4 address unless `CONFIG_CRUX_SSH_BIND_ADDRESS` is set. The EVKB board file binds only HTTPS.
- **AES.** In this profile AES in HTTPS and in the credential store is table-based, so its timing can depend on the key. That is accepted only while the profile is Experimental ([ADR-0034](https://github.com/wonny-labs/crux/blob/main/docs/decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md#decision)).
- **Sizes.** SSH and HTTPS use the same key slots, and each has a heap of its own.
  The values below are starting values, chosen on `native_sim`, a 64-bit simulation, with HTTPS and SSH in use at once.
  None is proven on a board.
  Measure your product under its own load before you reduce a value.
  [The image on Mbed TLS](https://github.com/wonny-labs/crux/blob/main/docs/ssh-integrated-image.md#the-image-on-mbed-tls) has the figures and their limits.

  | Resource | Value in `prj_web_ssh.conf` | Why this value |
  | --- | --- | --- |
  | Key slots, `CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT` | 24 | Zephyr's default of 16 leaves no slot free with three HTTPS connections beside SSH |
  | Heap of Mbed TLS, `CONFIG_MBEDTLS_HEAP_SIZE` | 140,000 bytes | The 120,000 bytes of `prj.conf` leave too little room beside SSH |
  | Heap of wolfSSH and wolfCrypt, `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE` | 262,144 bytes | Do not go below [the heap rule](https://github.com/wonny-labs/crux/blob/main/docs/ssh-wolf-provider.md#resource-use), whatever the peak: connections × max(45 KiB, two windows + 5 KiB), 180 KiB for four |
  | Stack of each SSH worker, `CONFIG_CRUX_SSH_WORKER_STACK_BYTES` | 16,384 bytes, the default | 16 KiB leaves [little margin](https://github.com/wonny-labs/crux/blob/main/docs/ssh-wolf-provider.md#resource-use) |
  | Stack of the SSH listener | 4,096 bytes | The test below prints the use on `native_sim` as `listener_stack_used` |
  | Stacks of the HTTPS server and the main thread | 16,384 bytes and, from the board file, 32,768 bytes | The use is unmeasured |

  When the key slots or the heap of Mbed TLS run out, TLS handshakes, logins and the first SSH host key fail.
- **Test.** In Crux, `scripts/test-template-web-ssh.sh` builds and starts this configuration on `native_sim` and drives HTTPS, `ssh` and `sftp` against it. No workflow of Crux runs it.

### Where the template stops

**The `native_sim` build cannot be logged in to.** There the console is an emulated UART that no terminal reaches, so nobody can make the first account, and the network is Zephyr's loopback, which no SSH client of the host reaches.
Crux's scenario `tests/framework/ssh` runs SSH on `native_sim` with its own configuration and types the setup from its own source ([its page](https://github.com/wonny-labs/crux/blob/main/tests/framework/ssh/README.md)). `tests/native/framework_web_ssh` does the same for `web_ssh`.

For a login you need a board. The template has board files for one, the RT1060-EVKB. [Try it on the RT1060-EVKB](#try-it-on-the-rt1060-evkb) is for `wolf_ssh`; the board file of `web_ssh` has the same changes for SSH.
Another board needs:

- its own `app/boards/<board>_<suffix>.conf`: the values of its `boards/<board>.conf`, for `wolf_ssh` without the web listen address, which exists only with web management;
- the devicetree roles of [Boards](#boards), with a console UART that a person reaches, and a network interface with an IPv4 address;
- a real entropy source and a watchdog, as [a product build](#make-a-product-build) requires;
- persistent storage. On a RAM disk, such as that of the RT1060-EVKB file, a reset loses the accounts, the SSH host key and every file;
- RAM for wolfSSH: both configurations set `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=262144`. No size, stack or timeout in them was measured on a board;
- a main thread stack large enough for the SSH start and the host key: neither configuration sets `CONFIG_MAIN_STACK_SIZE`. The board files for SSH set 32768, which was not measured on a board.

### The first login on a board

1. Open the serial console (`crux-serial0`). At `login:` type `!setup`, then a user name (here `operator`) and a password, twice. This first account is the administrator.
2. Note the log line `ssh started on port 22 host key SHA256:...` on the log UART.
3. From your computer run `ssh operator@<device-address> help`. Accept the host key only if the fingerprint that the client shows equals the one in the log. Then type the password.
4. `ssh operator@<device-address>` opens a shell, and `logout` ends it.
5. For a key login, run `ssh-keygen -t ed25519 -f operator-key` on your computer. On the console, or in an SSH shell, type `account key add operator ssh-ed25519 <base64>`, where `<base64>` is the second field of `operator-key.pub`. Then `ssh -i operator-key operator@<device-address>`.
6. To move files, run `sftp operator@<device-address>`, then `put update.bin /update/update.bin`, `ls -l /update` or `get /update/update.bin copy.bin`.

On `native_sim`, Crux's scenarios cover the password login, `help`, SFTP upload and download and, for `wolf_ssh`, the listing and the download of a log file. Only the one for `web_ssh` covers the key login.

### Try it on the RT1060-EVKB

You need the owner's approval for this board task, a J-Link, an Ethernet cable and a USB cable for the board's debug USB connector. Set the switches and jumpers, connect the probe and know the recovery as [the board page](https://github.com/wonny-labs/crux/blob/main/docs/boards/mimxrt1060_evkb.md) says. Steps 16 to 18, which use `test fault`, have no board run yet. The expected results come from the source and the `native_sim` scenarios, not from a published board record.

A reset or power cycle removes the account, the host key and all files. After each one, start again at step 5.

1. Build. In Crux's own workspace, first run `west config manifest.group-filter -- +crux-secure-management`, which replaces an existing filter, and `west update`, and use `crux/templates/product/app` in place of `product-x/app`. These steps build a development image: `development.conf`, a path relative to the application folder, adds the command of step 16.

   ```sh
   west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/evkb-ssh product-x/app -- -DFILE_SUFFIX=wolf_ssh -DEXTRA_CONF_FILE=development.conf -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
   ```

2. Connect the USB cable and open the serial port of the debug USB connector at 115200 baud, 8-N-1. It is the console and the log ([one UART](https://github.com/wonny-labs/crux/blob/main/docs/cli-contract.md#console-and-logging-on-one-uart), Experimental). Log lines can appear between the prompt and what you type; the console then prints the prompt and your text again, so go on typing. At a password prompt only the prompt returns after a log line; what you typed is kept.
3. Connect the Ethernet cable. Give your computer's port the address `192.168.77.1`, mask `255.255.255.0`.
4. Flash: `west flash -d build/evkb-ssh -r jlink`.
5. Read the log on the serial port. Expected: `file log on level=info`, `ssh started on port 22 host key SHA256:...` and `startup done phases=<n> failed=0`. Write down the fingerprint.
6. On the same port press Enter. At `login:` type `!setup`, then the user name `operator` and a password of your own of at least 12 characters, twice. Expected: `account created`.
7. On your computer run the next command. Accept the host key only if its fingerprint equals the one of step 5. Expected: the list of commands. After a reset the board has a new key: first run `ssh-keygen -R 192.168.77.2`.

   ```sh
   ssh operator@192.168.77.2 help
   ```

8. Make a test file of at most 65,536 bytes, the limit of this configuration, and open SFTP.

   ```sh
   head -c 30000 /dev/urandom > up.bin
   sftp operator@192.168.77.2
   ```

9. At `sftp>` type these commands. Expected: `up.bin` with 30000 bytes in the list.

   ```text
   put up.bin /update/up.bin
   ls -l /update
   get /update/up.bin down.bin
   ```

10. Wait one minute after the start, then download the log files. Expected: at least one file `log-<10 digits>.log`.

    ```text
    ls -l /log
    get /log/*.log
    put up.bin /log/up.bin
    bye
    ```

    Expected for the last `put`: refused, because the log area is read-only.
11. Compare: `cmp up.bin down.bin` prints nothing, and `grep 'start: boot' log-*.log` prints the first line of this start.
12. Try a wrong password. Expected: `ssh` refuses the login.

#### Test a planned restart

13. Download the log files that you want to keep (step 10), and keep them in a folder of their own: a later start can use the same file names. The restart removes the account, the host key and all files.
14. On the serial port press Enter. At `login:` type `operator`, then the password. At the prompt `> ` type `reboot`. Expected: `restart requested`, then the log of a new start with a line that contains `boot class=normal`.
15. Do steps 5 to 7 again: `!setup`, and `ssh-keygen -R 192.168.77.2` for the new host key.

#### Test the reset after a fatal error

Only a build with `development.conf` has the command `test fault` (`CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND`), and only on the serial port. It causes a real fatal error. The application is not stopped first, so connect nothing to the board's outputs.

16. Log in on the serial port as in step 14 and type `test fault`. Expected: the board resets at once. The answer `fatal error follows` can be cut or missing, because the reset does not wait for the serial port.
17. Read the log of the new start. Expected: one line that contains `boot class=fault counter=1` and one that contains `last fault fatal reason-3`. The counter is higher when other fault resets came shortly before; the reset after flashing can count as one.
18. Do step 6 again, log in on the serial port and type `status`. Expected, among the other lines, where `<ms>` is the uptime at the fault in milliseconds:

    ```text
    {"name":"device.boot","status":"ok","type":"text","value":"fault"}
    {"name":"device.last_fault","status":"ok","type":"text","value":"fatal reason-3 <ms>"}
    ```

    Reason 3 is Zephyr's kernel oops, which the command raises. If the value is `none`, the record did not survive the reset: write that down as a result.

Before you repeat step 16, wait for the log line `successful boot: boot counter cleared`, about five minutes after the start. The third fault reset without that pause starts safe mode, which has no application and no time synchronisation; `recovery exit` on the serial port leaves it.

#### Test the time in the log files

A log line has `wall=`, the time in UTC, only after a time server has answered. The board asks `192.168.77.1`, your computer, a few seconds after the start and then every 10 minutes. The steps use the time server of Windows (W32Time), because the default network of WSL2 does not pass the board's requests on to Linux. They were run on Windows. They need administrator rights, and they change a service, the registry and the firewall: on a company computer, get permission first. A company policy can overwrite the settings.

19. Open PowerShell with **Run as administrator** and turn the time server on. The [settings](https://learn.microsoft.com/en-us/troubleshoot/windows-server/active-directory/configure-authoritative-time-server) are those that Microsoft documents for Windows Server. The firewall rule lets only the board in.

    ```powershell
    $w32time = 'HKLM:\SYSTEM\CurrentControlSet\Services\W32Time'
    (Get-Service w32time).Status
    Get-ItemProperty "$w32time\Config" AnnounceFlags
    Get-ItemProperty "$w32time\TimeProviders\NtpServer" Enabled
    Set-ItemProperty "$w32time\Config" AnnounceFlags 5
    Set-ItemProperty "$w32time\TimeProviders\NtpServer" Enabled 1
    New-NetFirewallRule -DisplayName 'Crux board SNTP' -Direction Inbound -Protocol UDP -LocalPort 123 -RemoteAddress 192.168.77.2 -Action Allow
    Restart-Service w32time
    ```

    Write down the service status and the two values that the first four lines print. The [defaults](https://learn.microsoft.com/en-us/windows-server/networking/windows-time-service/windows-time-service-tools-and-settings) are 10 and 0.
20. With the board connected, check the server in the same window: `w32tm /stripchart /computer:192.168.77.1 /samples:3 /dataonly`. Expected: three lines with a time offset. An error means that Windows does not answer; go no further. This does not test the firewall rule.
21. Restart the board (step 14). Expected in the log of the new start: `sync action=apply-set reason=first-sync`. With `reason=timeout` or `reason=error` the board got no answer, for example because the network was not up yet. It asks again after 10 minutes; if that fails too, check the firewall rule and the cable.
22. Do steps 6 and 7 again, wait one minute, and download the log files (step 10). On your computer run `grep wall= log-*.log`. Expected: lines such as `up=81234 wall=2026-12-23T23:21:21.234Z wrn ...`, with the present time in UTC. A line has `wall=` if the clock was already set when the line was written to the file. So a message from before the time server answered can have it too.
23. Put Windows back in PowerShell run as administrator, with your own values from step 19 if they differ. If the service was not running in step 19, also run `Stop-Service w32time` at the end.

    ```powershell
    $w32time = 'HKLM:\SYSTEM\CurrentControlSet\Services\W32Time'
    Set-ItemProperty "$w32time\Config" AnnounceFlags 10
    Set-ItemProperty "$w32time\TimeProviders\NtpServer" Enabled 0
    Remove-NetFirewallRule -DisplayName 'Crux board SNTP'
    Restart-Service w32time
    ```

## Add a command

A module of your product adds commands to the command line at build time. This example adds `pump show` and `pump start` to the template application. The rules are in the framework's [specification](https://github.com/wonny-labs/crux/blob/main/docs/framework/design/framework-spec.md#32-context) and in [Registering module commands](https://github.com/wonny-labs/crux/blob/main/docs/cli-contract.md#registering-module-commands-at-build-time).

Create `app/src/pump.h`:

```c
/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PUMP_H
#define PUMP_H

#include <crux/cli.h>

#define PUMP_COMMAND_COUNT 2

/* The size is part of the declaration, because the record needs it at compile time. */
extern const crux_cli_command_t pump_commands[PUMP_COMMAND_COUNT];

#endif
```

Create `app/src/pump.c`. It holds the table and the handlers and includes no Zephyr header. The application thread that acts on the request is not part of the example:

```c
/* SPDX-License-Identifier: Apache-2.0 */
#include "pump.h"

#include <stdatomic.h>
#include <string.h>

#include <crux/app_management.h>

/* A handler runs on the thread of its session, so it only stores a request. An application thread,
 * which start creates and stop ends, carries it out; start clears it before that thread runs. */
static atomic_bool run_requested;

static crux_cli_result_t say(crux_cli_call_t *call, const char *text)
{
    return crux_cli_write(call, text, strlen(text));
}

static crux_cli_result_t pump_show(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                   void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    return say(call, atomic_load(&run_requested) ? "run requested\n" : "no request\n");
}

static crux_cli_result_t pump_start(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                    void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    /* Store the request before any output. */
    atomic_store(&run_requested, true);
    return say(call, "the pump will run\n");
}

/* Name, help line, permission, fewest and most arguments, channels, handler, context. */
const crux_cli_command_t pump_commands[PUMP_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("pump show", "Show the pump", CRUX_CLI_PERMISSION(CRUX_APP_PERMISSION_READ),
                     0u, 0u, CRUX_CLI_CHANNEL_SERIAL, pump_show, NULL),
    CRUX_CLI_COMMAND("pump start", "Start the pump", CRUX_CLI_PERMISSION(CRUX_APP_PERMISSION_WRITE),
                     0u, 0u, CRUX_CLI_CHANNEL_SERIAL, pump_start, NULL),
};
```

Create `app/src/pump_record.c`. The record puts the table into the image:

```c
/* SPDX-License-Identifier: Apache-2.0 */
#include "pump.h"

#include <crux/cli_zephyr.h>

CRUX_CLI_MODULE(pump, pump_commands);
```

Create `app/Kconfig`, so that a build can leave the commands out and keep the module:

```kconfig
config PUMP_CLI
	bool "pump commands"
	default y
	depends on CRUX_CLI_CONSOLE

source "Kconfig.zephyr"
```

Add to `app/CMakeLists.txt`, after the existing `target_link_libraries`. The record must be in the target `app`, or in a library that a Zephyr module declares, or the linker drops it:

```cmake
target_sources(app PRIVATE src/pump.c)
target_sources_ifdef(CONFIG_PUMP_CLI app PRIVATE src/pump_record.c)
target_link_libraries(app PRIVATE crux::cli crux::cli_zephyr)
```

Build as usual. The build prints the command list, which now holds the two commands, and fails on a module that breaks a rule. On `native_sim` only that printed list shows the result: the console there is an emulated UART that no terminal reaches, so a login needs a board ([why](#where-the-template-stops)). On a board, log in on the console and type `help`, then `pump show`.

- **Permissions.** A product command needs `app.read` when it only shows something and `app.write` when it changes something. The administrator has both, and the role `viewer` of `app.c` has `app.read`.
- **When a command answers "service unavailable".** `pump show` needs a successful `init`, no safe mode and no fault. `pump start` also needs the application running.
- **SSH.** To offer a command over SSH, in a [build with SSH](#serve-ssh-and-sftp) (the option `CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH` exists only there) set it to `y` and add `| CRUX_CLI_CHANNEL_SSH` to its channels. Without the option the build fails on such a command.
- **Names.** The names of the commands of Crux and of the framework, such as `account create` and `network set`, are taken: the build refuses a command with the same name.
- **Id.** `pump` is the module id: 1 to 24 characters of `[a-z0-9_]`, not starting with `crux_`, once in the image.

This example follows the module of Crux's commands scenario (`tests/framework/application/src/pump.c`). The template has no such module, and this exact code was not built.

## Change the roles

The framework has the role `administrator`, which the first account gets. The table `crux_app_access` at the end of `app/src/app.c` adds the product's own roles. It starts with one example, `viewer`, which has `status.read` and `app.read`.

1. Edit the table. [Roles of a product](https://github.com/wonny-labs/crux/blob/main/docs/framework/capabilities.md#roles-of-a-product) has the permissions, an example with a permission of the product, and what to keep in mind when you rename a role.
2. Run the image on `native_sim` and read the log. The table is accepted when the log shows `roles: administrator and N of the product` and no refusal line ([A table that is refused](https://github.com/wonny-labs/crux/blob/main/docs/framework/capabilities.md#a-table-that-is-refused)).
3. On the device, log in as the administrator and make the accounts: `account create <user> <role>`.

A copy made before the template had the table adds `CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES=y` to each of its configuration files (`prj*.conf`) and the table `crux_app_access` to `app/src/app.c` by hand.

`tests/framework/roles/src/test_template.c` in Crux tests the role `viewer` on `native_sim`, over the command line. Use it as a pattern for a test of your own roles.

## Make a product build

`app/prj.conf` is a development configuration: with `boards/native_sim_native_64.conf` it runs with the simulator's test entropy (`CONFIG_FAKE_ENTROPY_NATIVE_SIM`) and starts without a watchdog (`CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG`).
A product build, on the product's board, follows criteria 19 and 38 of the framework specification:

- It has none of `CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG`, `CONFIG_FAKE_ENTROPY_NATIVE_SIM`, `CONFIG_TEST_RANDOM_GENERATOR`, `CONFIG_CRUX_DEVELOPMENT_IMAGE`, `CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND`, `CONFIG_SHELL`, `CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS` and the debug snippet.
- It keeps `CONFIG_TASK_WDT_HW_FALLBACK=n`, `CONFIG_STACK_CANARIES=y` and, where the SoC supports it, `CONFIG_HW_STACK_PROTECTION=y`, with a watchdog timeout inside the range of its watchdog.
- It stores its data on a persistent medium in place of the RAM disk, and sets its own MAC address, IP address and SNTP server. To let an operator change the IP address, the medium must also save configuration ([network address](https://github.com/wonny-labs/crux/blob/main/docs/framework/capabilities.md#network-address)).

The reference board files already meet the first two rules; the `native_sim` files never do. Never add `app/development.conf` to a product build.

## Build a signed image

A product image boots through MCUboot, which checks the signature of the application before it runs it. Sysbuild builds MCUboot and the application as two images and signs the application, from `product-workspace`:

```sh
west build --sysbuild -b 'mimxrt1060_evk@B//qspi' -d product-x/build/signed product-x/app -- \
    -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
```

- **What it reads.** `app/sysbuild.conf` turns MCUboot on in RAM load with revert, with ECDSA P-256 signatures, the mode of Crux's [boot composition](https://github.com/wonny-labs/crux/blob/main/docs/boot-composition.md) for this board. `app/sysbuild/mcuboot.conf` and `app/sysbuild/mcuboot.overlay` hold MCUboot's values on the RT1060-EVKB. `app/sysbuild/mcuboot.conf` also sets `CONFIG_BUILD_OUTPUT_META=y`, so the MCUboot image writes the build record `zephyr.meta` that its SBOM needs ([MCUboot image](https://github.com/wonny-labs/crux/blob/main/docs/product-composition.md#mcuboot-image)). MCUboot runs from the QSPI Flash and keeps its RAM in OCRAM2, so copying the application into the SDRAM cannot overwrite it. MCUboot shares no boot data with the application, because Crux's boot composition keeps that data where the template keeps the framework's retained region. `west.yml` switches on the group `crux-boot`, which fetches MCUboot.
- **What it writes.** `build/signed/mcuboot/zephyr/zephyr.bin` is MCUboot. `build/signed/app/zephyr/zephyr.signed.bin` is the signed application, and `zephyr.signed.confirmed.bin` beside it is the same image padded to its slot and marked confirmed.
- **The key.** This command names no key, so Zephyr signs with MCUboot's published development key and logs a warning. That key is public: never program or ship an image signed with it. A product signs with its own key, kept outside every repository, and adds `-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"<key>\"` with the key's absolute path. [Signed release](https://github.com/wonny-labs/crux/blob/main/docs/product-release.md#signed-release-with-sysbuild-and-mcuboot) has the release commands.
- **Only with `--sysbuild`, only on the board.** Sysbuild reads these files only for `west build --sysbuild`, so the `native_sim` build and its Twister test stay as they are. There is no MCUboot for `native_sim`, so do not set `west config build.sysbuild True` in a workspace that builds for `native_sim`.
- **Another board.** The values in `app/sysbuild/` are the RT1060-EVKB's. A product on another board replaces them with its own, as [porting to a new board](https://github.com/wonny-labs/crux/blob/main/docs/porting-to-a-new-board.md) says for the boot files.

Build only: no board has booted, loaded or reverted these images, and CI signs them only with the development key; see "Not verified" in [Signed release](https://github.com/wonny-labs/crux/blob/main/docs/product-release.md#signed-release-with-sysbuild-and-mcuboot).

## Check the whole product repository

A product repository checks all its C and C++ sources with `--product`. Run it from the repository root, in CI and before a review. It needs Python 3.9 or later and nothing else.

```sh
python3 check_domain_includes.py --product .
```

It reads every C and C++ source file under the root, lexically, and applies two rules:

- **Everywhere** it fails on `<crux/thread.h>`, `<crux/sync.h>`, `<crux/queue.h>` and `<crux/serial.h>`. Other code may include `<zephyr/...>` headers, the composition interfaces and the other public Crux headers.
- **In `domain/`**, a folder of plain C product logic with no thread and no lock, it also fails on every `<zephyr/...>` header, the composition interfaces `<crux/NAME_zephyr.h>` and `<crux/NAME_linux.h>` and includes it cannot read. `domain/` is the default and is used only if it exists; the application template has none. Name other plain C directories with `--domain DIR`, once for each. The [Core product sample](https://github.com/wonny-labs/crux/blob/main/samples/core_product/README.md) shows such a domain; the script's header comment has the full rules.

Code that already uses a frozen header and has not moved yet is listed once with `--exclude PATH`, relative to the root, so that the check can run in CI and still catches every new use. Remove the entry when the code moves to Zephyr.

```sh
python3 check_domain_includes.py --product . --exclude app/src/legacy_threads.c
```

The check is lexical. For code that is compiled, the opt-in compiler warning of the frozen headers is the second layer: it sees what the preprocessor sees, including a header that a macro or another header pulls in. Define `CRUX_WARN_FROZEN_HEADERS` for a target that compiles only the product's own sources, as in [Choosing an API](https://github.com/wonny-labs/crux/blob/main/docs/choosing-an-api.md#frozen-for-new-product-code-thread-sync-and-serial).

```cmake
target_compile_definitions(product_adapters PRIVATE CRUX_WARN_FROZEN_HEADERS)
```

The warning is silent in the targets that Crux's own CMake creates. A Zephyr image usually adds the sources of Crux services to `app`. Those sources include frozen headers on purpose, so they warn if you define the macro on `app` (and fail under the template's `-Werror`). Put the product's adapters in their own library, or accept the warnings from Crux's sources, and rely on `--product` for `app`.

An adapter that calls Zephyr kernel objects (for example `k_msgq_*`) is the exception to that advice. Make it a source of the `app` target (`target_sources(app PRIVATE ...)`) and rely on `--product` for it, because the warning guard cannot be defined on `app`. Built as a plain `STATIC` library it can fail to link; see [Writing a product driver](https://github.com/wonny-labs/crux/blob/main/docs/writing-a-product-driver.md#static-libraries-and-kernel-objects).

`--domain DIR` resolves a quoted include only relative to the including file and to `DIR`, never through an include path. A layout with `include/` beside `src/`, where `#include "name.h"` is found through an include path, therefore fails, even though the header is inside `DIR`. Either spell the include relative to `DIR` (`"include/name.h"`), or leave that directory out of `--domain`. Leaving it out keeps only the frozen-header rule for it, so `<zephyr/...>` includes there are not caught.

## Why the application template is shaped this way

| Choice | Basis |
| --- | --- |
| The product repository is the west manifest repository and names everything it builds with | *Standard*: west "Workspaces", topology T2; Zephyr "Application Development" recommends starting from the `example-application` workspace application |
| A product workspace sits outside every other west workspace | *Standard*: west looks for a workspace from the current folder upwards and then at `ZEPHYR_BASE` (west "Basics"), and `west init` stops with "already initialized" when it finds one (west v1.5.0, `west/app/project.py`) |
| Crux, with the framework, is pinned by a full commit SHA before the first build | *Standard*: the west manifest documentation says that a branch revision does not give reproducible `west update` results ("Manifest Imports") |
| Zephyr and the modules come through the import of Crux's manifest | Decision (framework specification section 7.5): the copy builds with the Zephyr that Crux verified, as the framework's product integration check does |
| The template follows `main` and the first step pins it | *Project-specific workaround*: a manifest cannot name the commit that holds it |
| The Mbed TLS group is switched on in the manifest | *Standard*: west `group-filter`; the import of Crux blocks the wolf projects of that group by name |
| Board values live in `app/boards/<board>.conf` and `.overlay` | *Standard*: Zephyr "Setting Kconfig configuration values", `boards/<BOARD>.conf` of the application |
| The signed build is a sysbuild build with MCUboot, configured by `app/sysbuild.conf` | *Standard*: Zephyr "Sysbuild" (v4.5.0): sysbuild reads `sysbuild.conf` in the application folder, `SB_CONFIG_BOOTLOADER_MCUBOOT=y` adds MCUboot, and `sysbuild/mcuboot.conf` and `sysbuild/mcuboot.overlay` beside the application configure it |
| RAM load with revert and ECDSA P-256 | *Documented but optional*: two of the modes and signature types of Zephyr's `share/sysbuild/images/bootloader/Kconfig`. Chosen to match Crux's [boot composition](https://github.com/wonny-labs/crux/blob/main/docs/boot-composition.md), which builds them for the reference board; its update mode is not an adopted decision |
| No key in the repository; the product passes its own with `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE` | *Standard*: the sysbuild key option of Zephyr v4.5.0 (`share/sysbuild/images/bootloader/Kconfig`), whose default is MCUboot's published development key |
| MCUboot shares no boot data with the application | *Project-specific workaround*: Crux's boot composition keeps the shared data where the template keeps the framework's retained region, and the template has no update agent that would read it |
| The first test is a Twister console harness | *Standard*: Zephyr "Test Runner (Twister)", `harness: console` |
| The copy records `template-revision` under `self: userdata` | Decision; *documented but optional*: west manifest `userdata` |
| Template application sources include only the framework's interface headers, ISO C and public Crux headers | Decision (framework specification sections 7.3 and 7.5, criterion 48) |
| The product's log tag has a log source of its own, `app.product` | *Standard*: Zephyr "Logging" (v4.5.0), instance logging: each instance of a module is a log source with its own name. Declared in `logging/`, outside `app/`, because `<crux/logging_zephyr.h>` is a composition interface |
| One template application, `app/` with `src/main.c` and `src/app.c` | Decision (ADR-0032 M2) |

The rules behind these choices are in the framework's [specification](https://github.com/wonny-labs/crux/blob/main/docs/framework/design/framework-spec.md), section 7.5, and its [overview](https://github.com/wonny-labs/crux/blob/main/docs/framework/design/framework.md#how-a-product-joins).

## Style checks and contribution guide

Format, patch-style and include checks that run from a product root, and an advisory clang-tidy run on target code, are in [style/README.md](style/README.md). [CONTRIBUTING.md](CONTRIBUTING.md) is a contribution guide to copy to the product root: commits, pull requests, checks, independent review, protected paths and hardware operations.
