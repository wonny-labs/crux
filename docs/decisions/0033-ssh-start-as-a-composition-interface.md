# ADR-0033: The SSH start as a composition interface

Status: **Accepted** by the owner on 22 December 2026 at 07:47 UTC in chat, as recommended: "추천대로 진행" ("proceed as recommended"), relayed to the author. It amends [ADR-0004](0004-product-composition-of-management-services.md#the-owners-decisions) C8, as H1 states. ADR-0004 keeps its C8 row; this record says what changes.

**Reader:** Crux maintainers and anyone who builds a product with SSH on Crux. **Decision:** a product starts and stops the SSH server, with the command line and SFTP, through one composition interface: the CMake target `crux::ssh_zephyr` and the header `<crux/ssh_zephyr.h>`, Experimental. The SSH provider interface stays private. A third function, the host key fingerprint, is an [open question](#open-question).

## Context

- ADR-0004 C8 deferred phase 3 (SSH, the command line over SSH and SFTP) until the wolfSSL patch terms are confirmed. So far only test images start SSH, and they reach private headers and a private CMake function to do it.
- On 21 December 2026 the owner made SSH, with the command line and SFTP, a required feature of the first product. A product therefore needs a supported way to start SSH.
- The [composition interface rules](../composition-interfaces.md) govern how a product reaches a Zephyr-bound start (*project-specific*). The serial console start, `crux::cli_zephyr` with `<crux/cli_zephyr.h>`, is the model.

## Options

| Option | For | Against |
| --- | --- | --- |
| A. Keep C8 deferred | Nothing new to support | A product must reach private headers and wolfSSH types, or go without SSH |
| B. Publish the provider interface, `crux_ssh_provider_t` | The most freedom for a product | The provider's callbacks and wolfSSH's limits become a product contract |
| **C. A composition interface that starts and stops the server** | A product names no private header and no wolfSSH type; the settings stay in the `CONFIG_CRUX_SSH_*` Kconfig symbols | It departs from rules 2 and 4 of the composition interface rules, as the service thread progress hook does |

**Recommendation:** C.

## Decision

| Code | Decision | Reason |
| --- | --- | --- |
| H1 | Amends ADR-0004 C8. SSH is a public composition interface now: `crux::ssh_zephyr` and `<crux/ssh_zephyr.h>`, Experimental, with `crux_ssh_start()` and `crux_ssh_stop()`, which start and stop the server with the command line and SFTP that the build selects. | The first product needs SSH, and option C is the smallest public surface that lets a product start it without private headers. |

Scope. H1 decides the interface only. These parts of C8 and of the existing SSH rules do not change:

- The wolfSSL patch route and the licence stay open. wolfSSL and wolfSSH are GPL-3.0-or-later or commercial ([product dependencies](../product-dependencies.md)), and an image with SSH stays out of the default CI jobs.
- SSH needs the Wolf profile and refuses the Mbed profile.
- The provider interface `crux_ssh_provider_t` stays private (option B is not taken).

## Open question

`crux_ssh_host_key_fingerprint()`, a third function in `<crux/ssh_zephyr.h>`, goes beyond the two functions of H1. It copies the public `SHA256:` fingerprint of the host key, which a person compares with what an SSH client shows at the first connection. **Recommendation:** accept it. The rejected alternative is a start that prints the fingerprint itself, which would impose console output on every product. Until the owner decides, the function stays in the change that implements H1, marked as this open question.

## Consequences

- A product links `crux::ssh_zephyr` and calls `crux_ssh_start()` from its start code after the credential store, Access and, with the command line, the command tables have started. With `CONFIG_CRUX_SSH` the Zephyr module builds the server; without it, the module builds nothing for SSH. The order and the results are in the header and in [the SSH start](../composition-interfaces.md#the-ssh-start).
- The start loads the host key from the credential store and wipes its copy before it returns. The provider keeps its own copy and wipes it at stop ([SSH provider contract](../ssh-provider-contract.md)).
- The interface is Experimental ([ADR-0001](0001-application-boundary-and-api-stability.md#decision-4-api-stability-and-change-policy) decision 4).

## Decisions taken

H1, accepted by the owner on 22 December 2026 at 07:47 UTC in chat with the words quoted in the status line. The open question is not decided.
