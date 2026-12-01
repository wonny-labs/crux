# Crux naming registry

This page is for anyone who names code in Crux or in a Crux family repository.
It lists the tags that family repositories may use after the `crux` prefix, and says how to add a tag.
Owner: the Crux maintainers.
A change to this page is a pull request to this repository.

## Who may use the `crux` prefix

| Kind of repository | What it is | Names it uses |
| --- | --- | --- |
| Crux platform | This repository | `crux_` and `CRUX_`, as [CONTRIBUTING.md](../CONTRIBUTING.md#making-changes) defines, and `CONFIG_CRUX_` Kconfig symbols. Platform names carry no tag: the area follows the prefix directly, as in `crux_file_`. |
| Family repository | A repository listed in [Registered tags](#registered-tags) | Only the forms below, with its own tag |
| Product | Any other repository that builds on Crux or on a family repository | Never `crux_`, `CRUX_` or `CONFIG_CRUX_`: it uses its own prefix, as the [prefix rule](coding-guidelines.md#rules-for-driver-and-adapter-code) says |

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
| `straton` | `crux-straton` | Reserved: the repository is planned |

A reserved tag belongs to its planned repository.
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
- No check enforces this page.
  The reviewer of a change checks its names against the table.
  In the targets that the consumer boundary check covers, it refuses a link-time wrap of every `crux_*` symbol, so the refusal also covers the names of family repositories there ([verification and limits](native-interface-policy.md#verification-and-limits)).

## Industry practice

| Practice | Label | Source |
| --- | --- | --- |
| Each public name starts with the prefix of the area or subsystem it belongs to | Standard | Zephyr [naming guidelines](https://docs.zephyrproject.org/latest/contribute/style/naming.html) |
| A component's Kconfig symbols share a common prefix, and options start with the enabling symbol's name | Standard | Zephyr [Kconfig style](https://docs.zephyrproject.org/latest/contribute/style/kconfig.html) |
| One project root followed by the module name (`crux_<tag>_`) | Documented but optional: Mbed TLS requires it for its own names; Zephyr gives each area its own prefix without a shared root | [Mbed TLS coding standards](https://mbed-tls.readthedocs.io/en/latest/kb/development/mbedtls-coding-standards/) |
| A registry of tags kept in the root repository | Project-specific workaround: it keeps tags unique across repositories that no shared check covers | Not verified against an external source |
