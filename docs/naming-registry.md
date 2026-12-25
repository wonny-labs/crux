# Crux naming registry

This page is for anyone who names code in Crux or in a Crux family repository.
It holds the naming rules for Crux names, the registered area words and exceptions, and the tags that family repositories may use after the `crux` prefix, and says how to add a tag.
Owner: the Crux maintainers.
A change to this page is a pull request to this repository.

## Who may use the `crux` prefix

| Kind of repository | What it is | Names it uses |
| --- | --- | --- |
| Crux platform | This repository | `crux_` and `CRUX_`, as [CONTRIBUTING.md](../CONTRIBUTING.md#making-changes) defines, and `CONFIG_CRUX_` Kconfig symbols. Platform names carry no tag: the area follows the prefix directly, as in `crux_file_`. |
| Family repository | A repository listed in [Registered tags](#registered-tags) | Only the forms below, with its own tag |
| Product | Any other repository that builds on Crux or on a family repository | Never `crux_`, `CRUX_` or `CONFIG_CRUX_`: it uses its own prefix, as the [prefix rule](coding-guidelines.md#rules-for-driver-and-adapter-code) says |

## Rules for Crux names

These rules apply to every Crux platform name, the framework's included.
[ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md) decided them; its reasons stay there.
An area word is the word after `crux_`, as `file` in `crux_file_open`.

| Code | Rule |
| --- | --- |
| N1 | The root stays `crux_`, `CRUX_` and `CONFIG_CRUX_`. |
| N2 | Each component registers one area word, by default its directory name. A widely used short form is allowed when it is registered. One concept never has two spellings in a family. |
| N3 | A public function is `crux_app_*` if and only if its first parameter is the application context (`crux_app_context_t *`). Types that exist only for the hosted application are `crux_app_*`. Everything else is `crux_framework_*`. |
| N4 | The start function is `crux_framework_start()`; it takes the descriptor `struct crux_app` (`crux_app_t`). |
| N5 | Internal names take `crux_framework_` and `CRUX_FRAMEWORK_`, with no exception. Static functions, static file-scope variables, and names without linkage declared in private headers under `src/` need no prefix. External names are at most 40 characters long and distinct in their first 31 characters; a name that breaks this is reworded. |
| N6 | Kconfig `CONFIG_CRUX_FRAMEWORK` and `CONFIG_CRUX_FRAMEWORK_*`; CMake target `crux::framework`. |
| N7 | An existing Core name is renamed only for a broken standard rule or a real defect, in a later change. Other deviations are registered under [Registered exceptions](#registered-exceptions). |
| N8 | crux-codesys renames its five CMake variables `CRUX_APP_EXTENSION`, `CRUX_EXEC_LOCATION`, `CRUX_DEBUG_SEGV`, `CRUX_SECURITY_STUBS` and `CRUX_TLS_RSA` to `CRUX_CODESYS_*` in the pull request that moves its Crux pin to the merged Crux. Until then, `CRUX_APP_EXTENSION` is a temporary exception to the `app` area word. |
| N9 | This page records the rules and the registered names. [CONTRIBUTING.md](../CONTRIBUTING.md) points here in one line. |

## Registered area words

| Area word | Names | Used by |
| --- | --- | --- |
| `framework` | `crux_framework_`, `CRUX_FRAMEWORK_`, `CONFIG_CRUX_FRAMEWORK`, `crux::framework`, `<crux/framework.h>`, Twister ids `crux.framework.*` | The optional framework in `framework/` |
| `app` | `crux_app_`, `CRUX_APP_`, `<crux/app.h>`, `<crux/app_management.h>`; only for the hosted application (N3) | The framework's application interface |

The area words of the other Core components are not registered here (N2: each component registers one area word).

## Registered exceptions

| Name | Rule it departs from | Status |
| --- | --- | --- |
| `crux_app_restart()` | N3: it takes no application context | Registered: it also runs before `init`, when the caller has no context |
| `CRUX_WEB_MANAGEMENT_API_H`, `CRUX_WEB_SESSION_API_H` | Header guard after the header name | Registered, not renamed (N7) |
| `consumer_poc.periodic` | Twister id `crux.<area>.*` | Registered, not renamed (N7) |
| `CRUX_BENCH_*`, `CRUX_MBED_MGMT_*` | Kconfig prefix of tests and samples | Not renamed yet; N7 renames them in a later change |
| `CONFIG_CRUX_FILE_FATFS_RT1060*` | No board name in a Core Kconfig option | Not renamed yet; N7 renames them in a later change |
| `CRUX_APP_EXTENSION` | `app` is the framework's area word | Temporary, until the crux-codesys pull request of N8 merges |

## Registered short forms

N2 allows these short forms in the names listed here.
A name that is not listed spells the word in full.

| Short form | Full word | Names | Reason |
| --- | --- | --- | --- |
| `mgmt` | management | Core: `crux_mgmt_status*`, `CRUX_BUILD_MGMT_STATUS`. Framework: `crux_framework_mgmt_*`. Web: `crux_web_route_mgmt_*`. Tests and samples: `crux_mgmt_rt1060_*`, `CRUX_MGMT_NATIVE_DIR`, `crux_mgmt_services_*`, `CRUX_MBED_MGMT_*` (also a registered exception) | The full word breaks the N5 limit of 40 characters: `crux_framework_management_permissions_match` has 43. The `crux_mgmt_status*` names are public Core interface. Zephyr spells it the same way (`subsys/mgmt`, `img_mgmt`). |
| `supv` | supervisor | Framework: `crux_framework_supv_port_*` | The full word breaks the N5 limit of 40 characters: `crux_framework_supervisor_port_delete_channel` has 45, and every `crux_framework_supervisor_port_` name shares its first 31 characters. |

## Name forms for a family repository

`<tag>` is the registered tag in lower case and `<TAG>` is the same tag in upper case.

| Identifier | Form | Example for the tag `codesys` |
| --- | --- | --- |
| C function, type, exported variable | `crux_<tag>_...` | `crux_codesys_...` |
| Macro, enum constant, public header guard | `CRUX_<TAG>_...` | `CRUX_CODESYS_...` |
| Kconfig enabling symbol in a `Kconfig` file | `CRUX_<TAG>` | `config CRUX_CODESYS` |
| Kconfig enabling symbol in C, CMake and `.conf` files | `CONFIG_CRUX_<TAG>` | `CONFIG_CRUX_CODESYS` |
| Other Kconfig symbol in a `Kconfig` file | `CRUX_<TAG>_...` | `config CRUX_CODESYS_...` |
| Other Kconfig symbol in C, CMake and `.conf` files | `CONFIG_CRUX_<TAG>_...` | `CONFIG_CRUX_CODESYS_...` |

The upper-case form follows the Crux rule for macros, enum constants and header guards.
Kconfig adds `CONFIG_` in front of every symbol, so each Kconfig name appears in two rows.
Zephyr asks for a component's Kconfig symbols to share a prefix and warns of conflicts with external modules ([Kconfig style](https://docs.zephyrproject.org/latest/contribute/style/kconfig.html)), so the Kconfig forms carry the tag too.
The enabling symbol has no suffix after the tag, so that the repository's other Kconfig symbols can start with its name.
Zephyr's [Kconfig style](https://docs.zephyrproject.org/latest/contribute/style/kconfig.html) asks for that prefix on the options that belong to an enabling symbol.

A family repository uses no other `crux` name: only the enabling symbol and the forms with `<tag>_` or `<TAG>_` above.
It never puts a platform area or another repository's tag directly after `crux_`, and it never defines an untagged `crux_`, `CRUX_` or `CONFIG_CRUX_` name.

## Registered tags

| Tag | Repository | Status |
| --- | --- | --- |
| `fwk` | `wonny-labs/crux-controller` | Retired: the framework is part of Crux and uses the platform areas `framework` and `app` |
| `codesys` | `wonny-labs/crux-codesys` | Registered |
| `straton` | `crux-straton` | Reserved; the repository is not created yet (not verified) |

A reserved tag belongs to its repository.
No other repository uses it.

## Add a tag

1. Choose a tag that is not in the table and is not a platform area.
   From the root of this repository, `git grep -n -i -E 'crux_<tag>(_|\b)'` must find nothing.
   This one case-insensitive search covers the `crux_<tag>_`, `CRUX_<TAG>_` and `CONFIG_CRUX_<TAG>_` forms and the enabling symbol `CONFIG_CRUX_<TAG>`.
2. Open a pull request to this page that adds the row, before any code uses a name with the tag.
3. Use the tag only after that pull request is merged.

## Limits

- This page covers C identifiers, macros, header guards and Kconfig symbols.
  It registers no header paths, C++ namespaces, CMake targets, devicetree names, settings keys or operator-facing names.
- Checks enforce only part of this page: `scripts/framework/check_retired_prefix.py` fails on any name of the retired `fwk` tag, `tests/framework/tooling/test_framework_names.py` checks the framework's names against N3 and N5, and `tests/build/test_naming_registry.py` fails when a tracked source file outside `docs/` and outside the files that `check_retired_prefix.py` leaves out spells out a `crux_` name with `mgmt` or `supv` that [Registered short forms](#registered-short-forms) does not list; it does not see names that a macro builds by token pasting.
  The reviewer of a change checks the other names against the tables.
  In the targets that the consumer boundary check covers, it refuses a link-time wrap of every `crux_*` symbol, so the refusal also covers the names of family repositories there ([verification and limits](native-interface-policy.md#verification-and-limits)).

## Industry practice

| Practice | Label | Source |
| --- | --- | --- |
| Each public name starts with the prefix of the area or subsystem it belongs to | Standard | Zephyr [naming guidelines](https://docs.zephyrproject.org/latest/contribute/style/naming.html) |
| A component's Kconfig symbols share a common prefix, and options start with the enabling symbol's name | Standard | Zephyr [Kconfig style](https://docs.zephyrproject.org/latest/contribute/style/kconfig.html) |
| One project root followed by the module name (`crux_<tag>_`) | Documented but optional: Mbed TLS requires it for its own names; Zephyr gives each area its own prefix without a shared root | [Mbed TLS coding standards](https://mbed-tls.readthedocs.io/en/latest/kb/development/mbedtls-coding-standards/) |
| A registry of tags kept in the root repository | Project-specific workaround: it keeps tags unique across repositories that no shared check covers | Not verified against an external source |
