# ADR-0032: One repository for Crux and its optional framework

Status: **Proposed**. It amends [ADR-0001](0001-application-boundary-and-api-stability.md) and [ADR-0004](0004-product-composition-of-management-services.md) as stated under [Decisions](#decisions). The owner's acceptance, with their words, date and place, will be added to this line.

**Reader:** Crux maintainers and anyone who builds a product on Crux. **Decision:** the controller framework, today the separate repository `wonny-labs/crux-controller`, moves into this repository as an optional layer under `framework/`, with its full Git history. Crux stays usable without it. Its names are renamed once, before any release tag, to a set the owner has still to choose (M3).

## Context

- The framework is an optional composition layer above the Crux components. It starts the Crux services in a fixed order, supervises their health and hosts one application through an application interface. Until now it lived in its own repository, which pinned Crux by commit (ADR-0004 Route A).
- The two repositories change together. Reported by the merge facts check of 1 December 2026 (not re-checked here): 14 Crux pin moves in the framework repository in the 14 days to 1 December, 6 changes that needed a paired change in both, and 24 Crux public headers used by the framework.
- The owner directed the merge on 1 December 2026 at about 09:40 UTC in the Crux main session chat (relayed by that session): finish the merge of Crux and crux-controller and update the dependent repositories.
- Practice. One first-party repository with one version is common for an embedded platform and its own layers. Zephyr keeps kernel, drivers and subsystems in one repository and uses separate modules for parts with "their own life-cycle" (Zephyr modules documentation, https://docs.zephyrproject.org/latest/develop/modules.html). Label: *documented but optional*. A separate framework repository is common when its release cycle differs from the platform's. The framework has no release of its own and no tag, so that reason does not apply.

## Options

| Option | For | Against |
| --- | --- | --- |
| A. One repository now | One change and one review for a cross-layer change; no pin moves | The separate repository no longer proves the boundary by itself; Crux CI grows |
| B. Keep two repositories | The boundary is physical | Pin moves and paired changes continue at the rate above |
| D. Cheaper pin moves; decide later | Keeps the boundary; lower cost per move | Leaves the paired-change cost; the owner did not choose to wait |
| **E. One repository, this record, and an out-of-tree consumer check** | Keeps the boundary as an enforced check instead of a repository line | Needs new boundary checks (B-1 to B-4 below) |

**Recommendation:** E.

## Decisions

| Code | Decision | Reason |
| --- | --- | --- |
| M1 | One repository, one Zephyr module `crux`, one version. `<crux/version.h>` is the only version; the framework's own version header is removed. ADR-0008 applies unchanged. | Zephyr describes a module by one `zephyr/module.yml` at the repository root. Two versions for one tree would mislead. |
| M2 | Layout. `framework/` (public headers in `framework/include/crux/`, sources, OS port in `framework/ports/zephyr/`, build helpers in `framework/cmake/`); the base image in `applications/managed_controller/`; the framework product template in `templates/framework-product/`; tests in `tests/framework/`; documents in `docs/framework/`. | A separate root shows that the framework is a layer above the components and lets a path-based check enforce the direction. `ports/<os>/` and `applications/` follow existing Crux rules and owner decisions. |
| M3 | **Pending: the owner has not decided the names.** The public and internal names of the framework (function prefix, Kconfig prefix, CMake target and header names) are renamed once, before any tag, to one consistent set that the owner chooses. Until then the imported names stay unchanged. | Zephyr prefixes public APIs by area (https://docs.zephyrproject.org/latest/contribute/style/naming.html, *standard*). External identifiers must stay distinct in their first 31 characters (C99 and later, *standard*), which limits long prefixes. |
| M4 | A new interface category, **framework interface**, amends ADR-0001. F1: optional by Kconfig, default `n`. F2: depends only on public headers, public targets and composition interfaces. F3: no component depends on it. F4: its public headers are free of native headers, like any public header. F5: Experimental until a product has validated it on a board. F6: a gap is fixed in the Core component under that component's own interface decision, never by private reach-through. | ADR-0001 rule 4 governs composition interfaces. The framework consumes them and is not one of them, so it needs its own rules. |
| M5 | Amends ADR-0004 C1. Start order and supervision live only in the framework, built on Route A interfaces. Route A stays the way a product composes the services itself. The out-of-tree consumer test becomes check B-1. | Route A rejected a Crux-owned start order in Core. An optional layer outside `components/` keeps Core free of it. |
| M6 | No compatibility promise before the first tag: no aliases, no compatibility header. The rename carries a `BREAKING CHANGE:` footer, a machine-readable name map and a migration script for products. | ADR-0001 4.3 gives Experimental interfaces no deprecation period before `v1.0`; no tag exists (ADR-0008). |
| M7 | The history is imported with a move commit and `git merge --allow-unrelated-histories`, merged only with a merge commit (never squash or rebase). The old repository is frozen and archived only after the last product that pins it has moved to Crux; it is never deleted. Company copies are frozen, never rewritten. The old repository's security policy is not imported; it is input to the Crux security policy. | The merge keeps every original commit SHA as an ancestor of `main` (git-merge documentation, https://git-scm.com/docs/git-merge, *documented*). |
| M8 | This record supersedes the repository-boundary part of decision D3 of 7 November 2026, recorded outside this repository, and the "out-of-tree reference" row of the [architecture](../architecture.md). | Both assume a separate framework repository. |

### Boundary checks that replace the separate repository

| Check | Fails when |
| --- | --- |
| B-1 | An out-of-tree build of `templates/framework-product/`, copied outside the repository, needs anything but public headers, public targets and composition interfaces |
| B-2 | A file under `framework/` includes a private header or a `ports/` include path, or links a target other than `crux::` targets |
| B-3 | A file under `components/` includes a framework header, uses a framework name or links the framework target |
| B-4 | The template or a product fixture uses a framework-internal name or a `framework/src` path |

The existing Core boundary checks stay unchanged.

## Consequences

- The import cannot be undone in history. After the merge, the imported commits can leave `main` only by a force push, which `AGENTS.md` forbids. `git revert -m 1` of the merge removes the files, not the history.
- Every commit of the old repository's `main` up to the import point becomes an ancestor of Crux `main`. SHAs that were never on that `main` do not resolve in Crux: unmerged pull request heads and company copy commits. They stay in the archived repository or the company systems.
- A framework change gives a new Crux version to every product and to other family repositories that pin Crux.
- Crux CI grows by the framework jobs. Until the CI consolidation change, the framework jobs run as reusable workflows called by the Crux CI gate, not through the one tier map. This is a temporary departure from [ADR-0009](0009-tiered-ci.md) R6, which the consolidation change ends.
- More changes touch protected paths, and each needs its own approval.

## Follow-up changes

Each is its own reviewed change.

1. Import the history and set up the layout, then rename to the names of M3 (one pull request, separate commits, merged with a merge commit).
2. Consolidate CI and tooling into the one tier map, which ends the ADR-0009 R6 departure.
3. Add the boundary checks B-1 to B-4.
4. Update the documents: architecture, naming registry, composition interfaces, contributing rules, glossary and the framework guide.
5. Freeze the old repository, move its open issues, and archive it after the last product has moved.

## Decisions taken

None yet. On acceptance, this section lists M1 to M8 with the owner's words.
