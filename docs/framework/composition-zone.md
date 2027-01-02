# The composition zone

This page is the reference for the include rules of the source trees: what each tree may include and why. "Composition"
has four meanings; see the [glossary](../glossary.md#product-platform-and-composition).
The composition zone `framework/compose` mounts the file system and binds it to Crux File
(`framework/compose/storage_mount.c` implements the port `framework/src/storage_port.h`).

## Running the check

CI runs two checks in the `Boundary check` job: this repository's `scripts/framework/check_boundary.py`, with the headers
that Crux publishes, and the product include check, which comes from Crux. Both are in this repository. Run them from
the repository root:

```bash
python scripts/framework/check_boundary.py --crux-root .
python scripts/framework/check_include_domains.py --checker "$PWD/templates/product/check_domain_includes.py"
```

The first command checks the eight trees of `RULES` in the script: `tests/framework/fixture/image/src` (the `main()` of the base image and of
`minimal`), the trees of the framework module (`framework/include`, `framework/test/include`, `framework/src`, `framework/compose`,
`framework/ports/zephyr`), the fixture application `tests/framework/fixture` and the template application,
`templates/product/app`, against the public
`<crux/NAME.h>` headers of the checkout. The second is the product include check, the script
`templates/product/check_domain_includes.py` of Crux (see [the glossary](../glossary.md#boundary-and-zones)).
The second command runs it on a copy of the framework's tracked files. In product mode (`--product`) it reads every C
and C++ source of that copy, the tests included, and fails on
an include of `<crux/thread.h>`, `<crux/sync.h>`, `<crux/serial.h>` or `<crux/queue.h>`. Its stricter rules apply only
to a directory named `domain/`, which this repository does not have.

CI downloads that script from a fixed commit of Crux and checks its SHA-256 before it runs it (the step
`Run the product include check` of the `Boundary check` job). A second step of the job runs the same
script through the wrapper `check-includes.sh` of Crux, downloaded and checked the same way. The `devcontainer` job
checks that the script in this repository has the same SHA-256. Each command ends with a pass line on success.

Without `--crux-root`, `scripts/framework/check_boundary.py` checks the same rules but cannot tell that a `<crux/NAME.h>` name
is not a public header. The check skips each absent tree as long as at least one of the eight exists. If none exists
under `--repo`, because it ran from the wrong directory, the script exits with status 2 and says so, and it does not
report a pass.

## Why a zone

Crux publishes the File root binding as a composition interface, `<crux/file_zephyr.h>` with the
CMake target `crux::file_zephyr` (`docs/file-composition-interface.md` in Crux). It names a provider on purpose and it
is for the code that also mounts the file system. Portable code stays on `<crux/file.h>`. A boundary that lets the
portable core or `tests/framework/fixture/image/src` include the interface would let them name a provider, and a boundary without any way to
include it would leave File unusable. So the include is allowed in one directory and nowhere else. The Web
composition interface `<crux/web_zephyr.h>`, the console composition interface `<crux/cli_zephyr.h>`, the
progress composition interface `<crux/service_priority_zephyr.h>`, the erase composition interface
`<crux/credential_store_zephyr.h>`, the configuration saving interface `<crux/configuration_zephyr.h>` and the SSH
start `<crux/ssh_zephyr.h>` follow the same rule.

The portable core declares the port header and calls it. The zone implements it. The link joins them;
no include does. The port header lives in `framework/src`, so the rules of `framework/src` scan it, and it cannot
carry a Zephyr or composition include back into the core.

## The rules

| Tree | ISO C | Sockets profile | Public `<crux/NAME.h>` | Composition interfaces (`<crux/file_zephyr.h>`, `<crux/web_zephyr.h>`, `<crux/cli_zephyr.h>`, `<crux/service_priority_zephyr.h>`, `<crux/credential_store_zephyr.h>`, `<crux/configuration_zephyr.h>`, `<crux/ssh_zephyr.h>`) | Zephyr headers | Own tree | Other trees |
|---|---|---|---|---|---|---|---|
| `tests/framework/fixture/image/src` | yes | no | yes, except the frozen three | no, and any `<crux/NAME_zephyr.h>` or `<crux/NAME_linux.h>` fails by its name | none | yes | `<crux/framework*.h>` and `<crux/app*.h>` |
| `framework/compose` (the composition zone) | yes | no | yes | exactly those seven (`COMPOSITION_CRUX_HEADERS`) | the allow-list below, nothing else | yes | header files (`.h`) of `framework/src` (the port headers) |
| `framework/ports/zephyr` (the adapter zone) | yes | no | yes, except the frozen three | no | `FRAMEWORK_OS_ZEPHYR_HEADERS`, nothing else | yes | header files (`.h`) of `framework/src` (the port headers) |

The rules of `include`, `framework/src`, the fixture application and the template are in
[The trees of the framework module](#the-trees-of-the-framework-module).

The composition zone fails on a Crux private or port header (`file_native.h`, a nested `<crux/ports/...>` path),
on a Zephyr header that is not on the list, on any vendor or third-party header (`fsl_*.h`, `ff.h`,
`lfs.h`), on the Sockets profile and other POSIX headers, and on a quoted include that does not
resolve inside the zone, or to a `.h` file of `framework/src`. The rules restrict what the zone writes. A header of
`framework/src` that the zone includes is scanned under the `framework/src` rules. The scan forms are the same for
every tree: every file whatever its suffix, `#include`, `#include_next` and `#import`, continued lines, CRLF, digraph
and trigraph, comments removed, and a macro operand is a violation.

Without `--crux-root` any `<crux/NAME.h>` passes the shape test, and the seven composition interfaces are denied
outside the zone by name (`COMPOSITION_CRUX_HEADERS`); with it (CI always passes it), a `<crux/NAME.h>` that is not a
header Crux publishes fails, including `<crux/file_native.h>`. Against a Crux checkout, `<crux/file_zephyr.h>`,
`<crux/web_zephyr.h>`, `<crux/cli_zephyr.h>`, `<crux/service_priority_zephyr.h>`,
`<crux/credential_store_zephyr.h>`, `<crux/configuration_zephyr.h>` and `<crux/ssh_zephyr.h>` must be headers that Crux publishes under `components/*/ports/*/include/crux/`, and
any header found there is a composition interface that no other tree can include, whether or not this file names it.
Any other composition interface that Crux publishes stays out of the zone until a reviewed change lists it. The other
Web headers (`<crux/web.h>`, `<crux/web_session.h>`, `<crux/web_management.h>`), `<crux/tls_certificate.h>` and
`<crux/tls_certificate_start.h>` are ordinary public headers (Crux publishes them under `components/*/include/crux/`)
and keep the rule of every public `<crux/NAME.h>` header.

## The allow-list of Zephyr headers

`COMPOSITION_ZEPHYR_HEADERS` in `scripts/framework/check_boundary.py` is the whole list. There are no
wildcards. A header is on it only if mounting and binding the file system, or the web composition (see
[below](#the-web-composition)), needs it.

| Header | Why the zone needs it |
|---|---|
| `zephyr/fs/fs.h` | The mount API: `struct fs_mount_t`, `fs_mount`, `fs_unmount`, `fs_mkfs`, `fs_mkdir`, and `FS_FSTAB_DECLARE_ENTRY` and `FS_FSTAB_ENTRY`, which take a mount described in the devicetree as a `zephyr,fstab,...` node. `fs_statvfs` for the data root's allocation unit, `fs_unlink` for the settings file, and, for the factory reset, which empties [the directories of the volume](capabilities.md#directories-on-the-volume) without Crux File, `fs_stat`, `fs_dir_t_init`, `fs_opendir`, `fs_readdir`, `fs_closedir` and `fs_unlink`. Crux does not mount a file system for a product. |
| `zephyr/devicetree.h` | `DT_NODELABEL` and the other node-identifier macros that name the fstab node and read its `mount-point` and `disk-name`. `zephyr/fs/fs.h` does not include it (at the pinned Zephyr, `fs.h` includes only `sys/types.h`, `zephyr/sys/dlist.h` and `zephyr/fs/fs_interface.h`), yet its `FS_FSTAB_*` macros expand `DT_*` macros. The zone must include this header itself. |
| `zephyr/net/tls_credentials.h` | The TLS credential store, for the HTTPS management composition (see below). The zone registers the server certificate and key under the security tag that the Web composition names, and the Crux Web interface does not do that for a product. |

Left off on purpose, and why:

| Header | Why it is not on the list |
|---|---|
| `zephyr/storage/disk_access.h` | `disk_access_init` only tells a missing card from a failed mount. `fs_mount` reports both, and a product that must tell them apart can ask for the header in a reviewed change. |
| `ff.h` | The FatFs library header. Every reference composition in Crux includes it to declare a `FATFS` object. A mount that the devicetree describes as `zephyr,fstab,fatfs` makes Zephyr declare that object, so the zone does not need the header. |
| `zephyr/kernel.h`, `zephyr/sys/printk.h`, `zephyr/logging/log.h` | The composition returns a result code; the framework logs through Crux Logging and runs its threads in the adapter zone. `zephyr/kernel.h` and `zephyr/net/sntp.h` are allowed in the adapter zone `framework/ports/zephyr` and stay off this list, see [The adapter zone](#the-adapter-zone). |
| `zephyr/fs/littlefs.h`, `zephyr/fs/fs_sys.h` | Provider and file system specifics. The storage mount of the base image is FatFs. |
| `zephyr/drivers/*`, other `zephyr/net/*` headers (`zephyr/net/socket.h`, `zephyr/net/http/*`, `zephyr/net/net_if.h` and the rest), vendor `fsl_*.h` | Not part of binding a file system or the web server. A driver or network detail in the zone would be a second product layer, not a composition. `zephyr/net/tls_credentials.h` is the one network header on the list. |

A change to the list is a change of `scripts/framework/check_boundary.py`, of
`tests/framework/tooling/test_boundary.py` (`test_the_allow_list_is_the_reviewed_set` pins the set) and of this
page, in one reviewed pull request.

## The web composition

The HTTPS management interface (Mbed profile) is composed in `framework/compose`, as File is, by
`management_start.c`. The reason is that Crux publishes its binding to the Zephyr HTTP server as a composition
interface: `<crux/web_zephyr.h>` with the CMake target `crux::web_zephyr`. It declares `crux_web_start()`,
which binds the web core to Zephyr's HTTP server, its sockets and the TLS security tag, so only the
platform composition of a product calls it. That is the same reason as for `<crux/file_zephyr.h>`,
and the same rule follows: the include is allowed in `framework/compose` and fails in every other tree, with or
without `--crux-root`.

The zone also needs `zephyr/net/tls_credentials.h`. Crux expects the product to register the TLS
material under the security tag before it calls `crux_web_start()`, and the credential store is
Zephyr's. The public Crux headers do not wrap it, so the zone includes the Zephyr header itself.

Every other tree fails on `<crux/web_zephyr.h>` and on `zephyr/net/tls_credentials.h`.
`framework/compose/management_start.c` includes the Zephyr and composition headers named above, and no other entry is
needed for it. The route sources, the packaged page and the route table are not in the zone: they belong to the
target `app` and are named by `framework/management/management.cmake`, which `crux_framework_image()` of
`framework/CMakeLists.txt` includes for the image. Crux's route function equips Crux's own route sources with their
private include directories one source at a time, so no build file here adds an include path.

## The serial command line

The serial command line is composed in `framework/compose`, by `cli_start.c`. Crux publishes the start of
its console as a composition interface: `<crux/cli_zephyr.h>` with the CMake target `crux::cli_zephyr`
(built under `CONFIG_CRUX_CLI_CONSOLE`). It declares `crux_cli_serial_start()`, which binds the Crux console,
with its login and its first-account setup, to the UART that the devicetree alias `crux-serial0` names, so only the
platform composition of a product calls it. That is the same reason as for `<crux/file_zephyr.h>` and
`<crux/web_zephyr.h>`, and the same rule follows: the include is allowed in `framework/compose` and fails in every other tree, with or without `--crux-root`.

The same header gives the command records of the image, `crux_cli_zephyr_modules()`: each module, the framework's own
included, states its command table with `CRUX_CLI_MODULE()`. The zone collects the records and gives them to the portable
choice (`framework/src/cli_modules.c`); the tables that join go to `crux_cli_init()` of `<crux/cli.h>`, an ordinary
public header, with a guard that asks the framework before each command of an application module.

The zone names no Zephyr header for the console: the UART is chosen by the alias in the devicetree, and Crux opens it.
The Zephyr allow-list and the frozen headers do not change. `framework/compose/CMakeLists.txt` links `crux::cli_zephyr`
to the zone's library. Two record files need it outside that library, because a record must be in a source of the target
`app` or of a library of a Zephyr module, which Zephyr links whole:

- **The framework's own record,** `supervision_record.c`. The same build file compiles it into the Zephyr library
  `crux_framework` and links `crux::cli_zephyr` to that library. The zone's library would lose an object that nothing
  refers to.
- **A product's record file.** The build file of the product links `crux::cli_zephyr` to the target that compiles it. The
  `native_sim` scenario `commands` does so for its test module (`tests/framework/application`).

## The SSH start

SSH is composed in `framework/compose`, by `ssh_start.c`, under `CONFIG_CRUX_FRAMEWORK_SSH`. Crux publishes the start
of its SSH server as a composition interface: `<crux/ssh_zephyr.h>` with the CMake target `crux::ssh_zephyr`
([ADR-0033](../decisions/0033-ssh-start-as-a-composition-interface.md), built under `CONFIG_CRUX_SSH`, on the Wolf
profile or, Experimental, on [Mbed TLS with wolfCrypt for SSH](../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)). It declares `crux_ssh_start()`, which binds the Crux SSH entry points to the wolfSSH provider and the Zephyr
sockets, so only the platform composition of a product calls it; the same rule as for `<crux/cli_zephyr.h>` follows.
With SFTP it first starts the file area, unless an image with the update commands has started it in a step of its own. `file_area_start.c` composes the area under `CONFIG_CRUX_FRAMEWORK_FILE_AREA`
through the ordinary public headers `<crux/file_service.h>`, `<crux/file.h>` and `<crux/logging.h>`, with or without SSH. The zone
needs no Zephyr, wolfSSL or wolfSSH header. `framework/compose/CMakeLists.txt` links `crux::ssh_zephyr` to the zone's
library only.

## The supervision of the Crux service threads

The progress function of the Crux service threads is registered in `framework/compose`, by `supervision_start.c`.
Crux publishes the registration as a composition interface: `<crux/service_priority_zephyr.h>` with the CMake target
`crux::service_priority_zephyr` (built under `CONFIG_CRUX_THREAD` or `CONFIG_CRUX_UPDATE_AGENT`). It declares the identifiers of the
Crux service threads and `crux_service_progress_register()`, and only the platform composition, which owns the
watchdog, calls it (gap C8 of the [platform gaps](design/framework-platform-gaps.md)). The same rule follows:
the include is allowed in `framework/compose` and fails in every other tree, with or without `--crux-root`. The header includes only `<crux/status.h>`, so the Zephyr allow-list and the frozen
headers do not change. The zone maps the Crux identifiers to the framework's own (`framework/src/service_progress.h`),
so the portable core names no Crux type.
The update agent is no thread: with `CONFIG_CRUX_FRAMEWORK_UPDATE` its reports go to the
[interlock with a restart](capabilities.md#update-commands) and not to the watchdog.

## The factory reset

The factory reset (specification section 5.3) erases the accounts in `framework/compose`, by `access_start.c`.
Crux publishes the erase as a composition interface: `<crux/credential_store_zephyr.h>` with the CMake target
`crux::credential_store_zephyr`. Its calls take no session and check no permission, so the caller's trigger is the whole
protection, and only the platform composition calls them (gap C9 of the
[platform gaps](design/framework-platform-gaps.md)). The same rule follows: the include is allowed in
`framework/compose` and fails everywhere else. The header includes only `<crux/credential_store.h>`, so the Zephyr
allow-list and the frozen headers do not change.

## Configuration saving

In an image with a Settings File selection of Crux Configuration, `access_start.c` in `framework/compose` makes the
save provider ready once the volume is mounted and its roots are bound (gap C22 of the
[platform gaps](design/framework-platform-gaps.md)). Crux publishes that start as a composition interface:
`<crux/configuration_zephyr.h>` with the CMake target `crux::configuration_zephyr`, which exists only with a Settings
File selection (`CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER`). It declares `crux_config_zephyr_init()`, which must run
after the mount and before any load or save, so only the platform composition that mounts the volume calls it. The same
rule follows: the include is allowed in `framework/compose` and fails everywhere else. The header includes only
`<crux/configuration.h>`, so the Zephyr allow-list and the frozen headers do not change.
`framework/compose/CMakeLists.txt` links `crux::configuration_zephyr` to the zone's library only, under the same
symbol. No other Crux composition interface is on the list.

## The adapter zone

`framework/ports/zephyr` is the second zone, for the OS facilities of the framework: threads, sleeping, the SNTP query, the task
watchdog, the retained region and the fatal error handler. Crux offers threads and locks through `<crux/thread.h>` and
`<crux/sync.h>`, but the framework uses Zephyr directly for them, and that use has one place to live. The portable core
in `framework/src` declares a small port header, calls it, and the adapter in `framework/ports/zephyr` implements it with Zephyr
calls. The link joins them; no include does.

The adapter zone may include ISO C headers, public `<crux/NAME.h>` headers except the frozen three, its own tree,
header files (`.h`) of `framework/src` and the Zephyr headers of `FRAMEWORK_OS_ZEPHYR_HEADERS` in
`scripts/framework/check_boundary.py`, no wildcard: `zephyr/kernel.h`, `zephyr/net/sntp.h` and the supervision headers of
[the section below](#the-supervision-headers-of-frameworkportszephyr). It fails on the Sockets profile and other POSIX headers,
on `<crux/file_zephyr.h>` and any other composition interface, on every other Zephyr header (`zephyr/sys/printk.h`,
`zephyr/logging/log.h`, a driver header, any other network header, `zephyr/net/socket.h` included), on a vendor or
third-party header, and on a quoted include that does not resolve inside the zone or to a `.h` file of
`framework/src`.

`tests/framework/fixture/image/src`, `framework/compose`, `framework/src` and `include` keep failing on `zephyr/kernel.h` and on
`zephyr/net/sntp.h`, and a quoted include of a `framework/ports/zephyr` header fails in each of them, as a quoted include of a
composition zone header does.

The two headers that are not supervision headers, each with a reason:

| Header | Why the zone needs it |
|---|---|
| `zephyr/kernel.h` | Threads and sleeping, the OS facilities the zone exists for. |
| `zephyr/net/sntp.h` | The Zephyr SNTP library, for the time synchronisation adapter. See below. |

Why `zephyr/net/sntp.h`: Crux provides no SNTP client and leaves the choice of a time source to the product,
because its Time contract designates the product as the owner of the Time Authority. The Zephyr SNTP library is a
maintained alternative to a product-written packet parser, and the public Crux interface offers no time-source
client. The adapter uses the library's string-based query (`sntp_simple()`), so it includes no socket type and no
socket header itself, and the rule keeps `allow_sockets` off for the zone. The check reads direct includes only; the
allow-list entry allows the include and nothing else. The one source that uses it is `framework/ports/zephyr/time_sync_zephyr.c`.

Why `zephyr/kernel.h` is not on the composition zone's list: that zone exists to mount a file system
and bind it to Crux and to start the web server and the console, and `COMPOSITION_ZEPHYR_HEADERS` names only what that
needs. The kernel header is the entry point to every kernel facility. If the composition zone could include it, a mount
routine could grow thread code that belongs in the adapter zone, and the composition zone would stop being a narrow
composition. The two zones stay separate, each with an exact list, and a change to either list is a reviewed change of
`scripts/framework/check_boundary.py`, of `tests/framework/tooling/test_boundary.py` (`test_the_allow_list_is_the_reviewed_set` and
`test_the_module_adapter_allow_list_is_the_reviewed_set` pin the two sets) and of this page, in one pull request.

The same limit applies as for the composition zone: the check reads includes only, so the adapter zone adds no include
path. The module builds the sources of `framework/ports/zephyr` into its library (`framework/CMakeLists.txt`), with
`-Wall -Wextra -Werror`.

### The frozen Crux headers

Every tree except `framework/compose` also fails on `<crux/thread.h>`, `<crux/sync.h>` and `<crux/serial.h>`
(`FROZEN_CRUX_HEADERS` in `scripts/framework/check_boundary.py`), although they are public headers, so the
statements above about public `<crux/NAME.h>` headers hold for every other name. The framework uses
Zephyr directly for threads, and the rule keeps a later change from bringing the Crux contracts back. The rule is a
field of the `Rule` of each tree. It does not change `framework/compose`. Adding or removing a
name is a reviewed change of the script, of `tests/framework/tooling/test_boundary.py` and of this page.

The check refuses a `<crux/NAME.h>` that Crux does not publish: with `--crux-root`, which CI always passes, in
every tree, the composition zone included, and the product include check refuses `<crux/queue.h>` in every source of
the repository. `tests/framework/tooling/test_boundary.py` (`RemovedCruxQueue`) checks the first. Without `--crux-root` the name
passes the shape test, as any unknown `<crux/NAME.h>` does (see [Running the check](#running-the-check)).

## The trees of the framework module

The framework is part of the Zephyr module `crux` of this repository (`zephyr/module.yml`). Its sources live in four
checked trees, each with a rule of its own in `RULES`. The `main()` of the image has `tests/framework/fixture/image/src`, the fixture application
of its scenarios has a sixth tree and the template application a seventh (both below):

| Tree | Holds | May include |
|---|---|---|
| `framework/include` | The interface headers `<crux/framework.h>`, `<crux/app.h>` and `<crux/app_management.h>`, which a product includes; `framework/test/include` holds the test-only `<crux/framework_test.h>` | ISO C, public `<crux/NAME.h>` headers except the frozen three, its own tree |
| `framework/src` | The portable core: the startup sequence and the start function, the time synchronisation glue and policy, the management policy, the supervision rules and the port headers | ISO C, public `<crux/NAME.h>` headers except the frozen three, its own tree, `<crux/framework*.h>` and `<crux/app*.h>`; no Zephyr header and no Sockets profile |
| `framework/compose` | The composition zone of the module: the storage mount, the start of Access and configuration saving, the start of web management, the start of the serial command line and the status items and commands of health supervision | see [The rules](#the-rules) |
| `framework/ports/zephyr` | The adapter zone of the module: the SNTP query and its thread, the health supervision (supervisor thread, task watchdog, retained region, fatal error handler, reboot thread), the storage worker and the application thread | see [The adapter zone](#the-adapter-zone) |
| `tests/framework/fixture/image/src` | `main()` of the base image and of `minimal` | see [The rules](#the-rules) |

A `<crux/framework*.h>` or `<crux/app*.h>` header must name a file of `framework/include/crux/` or `framework/test/include/crux/`. `tests/framework/fixture/image/src` may include it, because
the base image's `main()` calls the start function; it may not include a header of `framework/src`. Neither zone of
the module may include it, and the two zones reach neither `tests/framework/fixture/image/src` nor each other.

### The fixture application

The fixture application of the `native_sim` scenarios (`tests/framework/fixture`) has a rule of its own,
because specification section 7.3 asks that every source of the fixture application lie in a checked tree, and
because it shows that an application reaches the framework only as a product does. It may include ISO C headers,
`<crux/framework*.h>` and `<crux/app*.h>`, public `<crux/NAME.h>` headers except the frozen three, its own tree and one Zephyr header,
`zephyr/kernel.h`, for its threads (the application uses Zephyr directly for threads, specification section 3.2).
A header of the framework's source trees, a composition interface, the Sockets profile and every other Zephyr header
fail. The scenarios' own sources beside it (`tests/framework/<scenario>/src`) are tests and have no rule.
`tests/framework/tooling/test_boundary.py` (`FixtureApplication`) checks both sides.

### The template application

The template application (`templates/product/app/`, ADR-0032 M2, specification section 7.5) has a rule of its own, because criterion 48 asks
that the boundary check cover the template folder and that a copy start with no framework logic. Every file of the
folder is a template source, its tests included. It may include ISO C headers, `<crux/framework*.h>` and `<crux/app*.h>`, public
`<crux/NAME.h>` headers except the frozen three and its own tree. Every Zephyr header, the Sockets profile, a header of
another tree of this repository and every Crux composition interface fail. A `<crux/NAME_zephyr.h>` or
`<crux/NAME_linux.h>` header fails by its name (`COMPOSITION_NAME`), so the rule holds without `--crux-root`; `tests/framework/fixture/image/src`
has the same name rule. `tests/framework/tooling/test_boundary.py` (`TemplateApplication`) checks it. `scripts/framework/check_template.py`
checks its build files: they add no source or include path from outside the folder.

A C or C++ source or header under `tests/framework/fixture/image/`, `framework/`, `tests/framework/fixture/` or
`templates/product/app/` that lies in none of the checked trees fails the check (`MODULE_TREES` in `scripts/framework/check_boundary.py`), so
a source cannot escape the rules by its place. Build files, the web assets of `framework/management/` and the data
files of `tests/framework/fixture/image/conf/` and `tests/framework/fixture/image/boards/` are not sources.

### The supervision headers of `framework/ports/zephyr`

The health supervision of the framework uses Zephyr directly, as the ports-and-adapters split of the
framework puts every OS call in an adapter zone: the portable core in `framework/src` decides, and
`framework/ports/zephyr` carries the decision out. Crux System gives the one hardware watchdog activation, the
reset cause and the software reset; it has no task watchdog, no retained memory and no fatal error
hook, so the public interface is not enough for these. `FRAMEWORK_OS_ZEPHYR_HEADERS` in
`scripts/framework/check_boundary.py` holds `zephyr/kernel.h`, `zephyr/net/sntp.h` and these headers, each with a reason:

| Header | Why `framework/ports/zephyr` needs it |
|---|---|
| `zephyr/task_wdt/task_wdt.h` | One task watchdog channel per supervised framework thread, with no hardware fallback (`task_wdt_init(NULL)`); the supervisor feeds the Crux watchdog only while no channel has expired. Established mechanism: Zephyr's task watchdog. |
| `zephyr/retention/retention.h` | The retained region of the boot counter and the last-fault record, with Zephyr's prefix and checksum over a retained memory device. The region is small and read as a whole, so the framework uses this API for it and not the retained memory driver below. Established mechanism: Zephyr's retention subsystem. |
| `zephyr/fatal.h` | The framework's `k_sys_fatal_error_handler()`, which writes a minimal record and resets the device; `k_fatal_halt()` serves a build with `CONFIG_CRUX_FRAMEWORK_FATAL_RESET=n`. Established mechanism: Zephyr documents the handler as the place of an application's fatal error policy (`include/zephyr/fatal.h`). |
| `zephyr/sys/reboot.h` | `sys_reboot()` in the fatal error handler only. The public interface is not enough: `crux_system_reset()` takes a lock and refuses interrupt context, and on a Cortex-M the handler runs in the fault exception. Every other reset of the framework goes through Crux System. Established mechanism: Zephyr's default handler makes the same call with `CONFIG_RESET_ON_FATAL_ERROR` (`kernel/fatal.c`). |
| `zephyr/device.h` | The device of the retained region, for the retention API, and that of the crash record. |
| `zephyr/devicetree.h` | The lookup of the retained region by its node label `crux_framework_retained`, which the board overlay names, and of the crash record's memory by `crux_framework_crash`. |
| `zephyr/debug/coredump.h` | The core dump backend that puts Zephyr's core dump into the crash record. Established mechanism: Zephyr documents the backend interface for a backend of the image (`CONFIG_DEBUG_COREDUMP_BACKEND_OTHER`). |
| `zephyr/drivers/retained_mem.h` | The memory of the crash record. The retention API is not used for it, because it renews one checksum over the whole area at every write, and a half-written dump would look valid. Established mechanism: Zephyr's retained memory driver interface. |
| `zephyr/storage/flash_map.h` | The partition of the reset record, which lies outside every volume (specification section 5.7). Established mechanism: Zephyr's flash map, as the stores of Crux's update agent use it. |
| `zephyr/drivers/flash.h` | The page layout of that partition: each copy of the record has an erase page of its own. Established mechanism: Zephyr's flash page layout interface. |

`tests/framework/fixture/image/src`, the composition zone, the core and `include` keep failing on each of them, except
`zephyr/devicetree.h`, which the composition zone already has. `tests/framework/tooling/test_boundary.py`
(`FrameworkAdapterSupervision`) pins the set and checks both sides.

## What the zones do not cover

- The CMake side. The check reads includes only and does not see include paths from CMake. The
  composition zone is built as its own library (`framework/compose/CMakeLists.txt`) that links `crux::file_zephyr`
  privately, so no other target gets an include path to it. `crux::cli_zephyr` has the two exceptions
  [above](#the-serial-command-line). `tests/framework/tooling/test_boundary.py`
  keeps checking that `tests/framework/fixture/image/CMakeLists.txt` adds none, and `tests/framework/tooling/test_file.py` checks that
  only the composition zone's library links `crux::file_zephyr` and that the zone adds no
  include path.
- Whether a mount works. The check does not run anything.
