# ADR-0032: One repository for Crux and its optional framework

Status: **Accepted** by the owner on 1 December 2026 in the Crux main session chat: M1 to M8 and the naming rules N1 to N9, listed under [Decisions taken](#decisions-taken). It amends [ADR-0001](0001-application-boundary-and-api-stability.md) and [ADR-0004](0004-product-composition-of-management-services.md) as stated under [Decisions](#decisions). The owner's words, their order and the earlier naming choice that they replaced are in the [approval record](../history/adr-0032-record.md).

**Reader:** Crux maintainers and anyone who builds a product on Crux. **Decision:** the controller framework, today the separate repository `wonny-labs/crux-controller`, moves into this repository as an optional layer under `framework/`, with its full Git history. Crux stays usable without it. All its names, public and internal, are renamed once, before any release tag, to the `crux_framework_` and `crux_app_` areas (M3). Products start from one framework-based starter image, `templates/product/app/` (M2).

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
| M2 | Layout. `framework/` (public headers in `framework/include/crux/`, sources, OS port in `framework/ports/zephyr/`, build helpers in `framework/cmake/`); tests in `tests/framework/`; documents in `docs/framework/`. **One starter image:** `templates/product/app/` is framework based and is the single maintained source of the main image, built by CI on every change; its sources are `src/main.c` and `src/app.c`. The Core example that runs its own threads moves from the template to `samples/`. No `applications/` folder exists until a second image with a purpose name is needed; a Crux-written loader, if ever, goes later under `applications/<purpose>/`. The MCUboot configuration of the image sits in `templates/product/app/sysbuild/mcuboot/`; the EVKB MCUboot board files stay in `zephyr/boot/boards/<board>/` until decision record A4 (boot build hook) says how an application refers to them. `samples/` stays; no `examples/` folder. | A separate root shows that the framework is a layer above the components and lets a path-based check enforce the direction. One source per image avoids two copies that drift apart; Zephyr's `example-application` and nRF Connect SDK applications are built and tested where they live (*documented but optional*). Settings for another image of the build go in `sysbuild/<image>/` of the main application (Zephyr sysbuild, "Zephyr application configuration directory", https://docs.zephyrproject.org/latest/build/sysbuild/index.html, *standard*). The bootloader is upstream MCUboot, configured and never copied, so no folder is named after it. |
| M3 | Names, renamed once before any tag, by the rules N1 to N9 under [Names (M3)](#names-m3). Start function `crux_framework_start()`. Application interface `crux_app_*`, with the descriptor `struct crux_app` (`crux_app_t`). Framework status, state, service and health names `crux_framework_*` and `CRUX_FRAMEWORK_*`. Kconfig `CONFIG_CRUX_FRAMEWORK` and `CONFIG_CRUX_FRAMEWORK_*` for every option; no `CONFIG_CRUX_APP*`. CMake target `crux::framework`. Public headers `<crux/framework.h>`, `<crux/app.h>` (includes `<crux/framework.h>`) and `<crux/app_management.h>`, in `framework/include/crux/`. The test-only header `<crux/framework_test.h>` sits in a test-only include root, never in the public one. | Public names start with the area they belong to (Zephyr naming guidelines, https://docs.zephyrproject.org/latest/contribute/style/naming.html, *standard*), and Kconfig options start with the enabling symbol (Zephyr Kconfig style, https://docs.zephyrproject.org/latest/contribute/style/kconfig.html, *standard*). "app" is the short form that ESP-IDF, Android and Matter use in identifiers (*documented but optional*); `crux_start()` was rejected because Core does not own startup (ADR-0004). Test controls stay out of a public include root, as [CONTRIBUTING.md](../../CONTRIBUTING.md) requires. |
| M4 | A new interface category, **framework interface**, amends ADR-0001. F1: optional by Kconfig, default `n`. F2: depends only on public headers, public targets and composition interfaces. F3: no component depends on it. F4: its public headers are free of native headers, like any public header. F5: Experimental until a product has validated it on a board. F6: a gap is fixed in the Core component under that component's own interface decision, never by private reach-through. | ADR-0001 rule 4 governs composition interfaces. The framework consumes them and is not one of them, so it needs its own rules. |
| M5 | Amends ADR-0004 C1. Start order and supervision live only in the framework, built on Route A interfaces. Route A stays the way a product composes the services itself. The out-of-tree consumer test becomes check B-1. | Route A rejected a Crux-owned start order in Core. An optional layer outside `components/` keeps Core free of it. |
| M6 | No compatibility promise before the first tag: no aliases, no compatibility header. The rename carries a `BREAKING CHANGE:` footer, a machine-readable name map and a migration script for products. | ADR-0001 4.3 gives Experimental interfaces no deprecation period before `v1.0`; no tag exists (ADR-0008). |
| M7 | The history is imported with a move commit and `git merge --allow-unrelated-histories`, merged only with a merge commit (never squash or rebase). The old repository is frozen and archived only after the last product that pins it has moved to Crux; it is never deleted. Company copies are frozen, never rewritten. The old repository's security policy is kept as `docs/framework/security.md` only until the Crux security policy change (#654) merges and takes over its content. | The merge keeps every original commit SHA as an ancestor of `main` (git-merge documentation, https://git-scm.com/docs/git-merge, *standard*). |
| M8 | This record supersedes the repository-boundary part of decision D3 of 7 November 2026, recorded outside this repository, and the "out-of-tree reference" row of the [architecture](../architecture.md). The single maintained starter image is `templates/product/app/`, which differs from the `applications/` layout of 9 November 2026 for this image; the owner did not decide the fate of the names `io_controller` and `managed_controller` (`managed_controller` was rejected as the name of this image), so they are unaffected, and a follow-up change updates the architecture's Applications section. | Both assume a separate framework repository. |

### Names (M3)

| Code | Rule | Reason |
| --- | --- | --- |
| N1 | The root stays `crux_`, `CRUX_` and `CONFIG_CRUX_`. | A shorter root such as `cx_` is used elsewhere and still leaves names that clash in 31 characters; two roots would give two spellings. |
| N2 | Each component registers one area word, by default its directory name. A widely used short form is allowed when it is registered. One concept never has two spellings in a family. | Zephyr uses short forms such as `mgmt` and `fs` as header folders (`include/zephyr/mgmt/`, `include/zephyr/fs/`). This relaxes the draft rule that the area word must be the directory name (*project-specific*). |
| N3 | A public function is `crux_app_*` if and only if its first parameter is the application context (`crux_app_context_t *`). Types that exist only for the hosted application are `crux_app_*`. Everything else is `crux_framework_*`. | The receiver gives the area, as in Zephyr's object-first style (`k_sem_take(struct k_sem *)`, *documented but optional*). The rule can be checked by a parser. |
| N4 | The start function is `crux_framework_start()`; it takes the descriptor `struct crux_app` (`crux_app_t`). | The descriptor is not the context, so N3 makes the function a framework name. |
| N5 | Internal names take `crux_framework_` and `CRUX_FRAMEWORK_`, with no exception. Static functions and static file-scope variables need no prefix, and names without linkage (types, macros, constants) declared in private headers under `src/` stay unprefixed. External names are at most 40 characters long and distinct in their first 31 characters; names that would break this are reworded. | External identifiers are significant to 31 characters (C99 and later, https://en.cppreference.com/w/c/language/identifier, *standard*). The 40-character cap is the framework's existing name check (*project-specific*). A second, short internal prefix would be a second spelling of the area. Static and no-linkage private names are invisible to other translation units, so they cannot clash with another area. |
| N6 | Kconfig `CONFIG_CRUX_FRAMEWORK` and `CONFIG_CRUX_FRAMEWORK_*`; CMake target `crux::framework`. | Kconfig options start with the enabling symbol (Zephyr Kconfig style, *standard*). |
| N7 | Existing Core names are renamed only for a broken standard rule or a real defect, in a later change: the Kconfig prefixes in tests and samples (`CRUX_M3_*`, `CRUX_BENCH_*`, `CRUX_MBED_MGMT_*`) and the board name in a Core Kconfig option (`CONFIG_CRUX_FILE_FATFS_RT1060*`). Other deviations are registered as exceptions, including the two web header guards (`CRUX_WEB_MANAGEMENT_API_H`, `CRUX_WEB_SESSION_API_H`) and the Twister id `consumer_poc.periodic`; the owner confirmed the question "header guard와 test 이름은 이번에 등록만" ("header guards and test names: register only, this time") with "모두 확정". | The coding guidelines forbid renaming existing interfaces for consistency alone. |
| N8 | The Crux import-and-rename pull request merges first. crux-codesys renames its five CMake variables `CRUX_APP_EXTENSION`, `CRUX_EXEC_LOCATION`, `CRUX_DEBUG_SEGV`, `CRUX_SECURITY_STUBS` and `CRUX_TLS_RSA` to `CRUX_CODESYS_*` in the same pull request that moves its Crux pin to the merged Crux. Until that pull request merges, registering the `app` area word while `CRUX_APP_EXTENSION` is still in crux-codesys is a recorded temporary exception; it ends with that pull request. The owner answered the question "crux 통합을 먼저 하고 crux-codesys는 이름 변경과 pin 갱신을 한 PR로 나중에 할까요?" ("Integrate Crux first, and do the crux-codesys rename and pin move later in one PR?") with "통합 먼저" ("integration first"), in the Crux main session chat on 1 December 2026 at about 12:55 UTC. | A family uses its tag (`CRUX_CODESYS_*`). The exception is safe for a short time: `CRUX_APP_EXTENSION` is a CMake variable, so it clashes with no C name of the `app` area. |
| N9 | The rules and the registered names are recorded in `docs/naming-registry.md`, with a one-line pointer in `CONTRIBUTING.md`. Both edits are part of the import-and-rename change, not of this record. | One home for the rules. The decision record convention says accepting a record does not change protected paths; each change is its own reviewed change. |

### Boundary checks that replace the separate repository

| Check | Fails when |
| --- | --- |
| B-1 | An out-of-tree build of `templates/product/`, copied outside the repository, needs anything but public headers, public targets and composition interfaces |
| B-2 | A file under `framework/` includes a private header or a `ports/` include path, or links a target other than `crux::` targets |
| B-3 | A file under `components/` includes a framework header, uses a framework name or links the framework target |
| B-4 | The template or a product fixture uses a framework name that no public framework header declares, or a `framework/src` path; or a `crux_fwk_` token remains anywhere in the tree |

The existing Core boundary checks stay unchanged.

## Consequences

- The import cannot be undone in history. After the merge, the imported commits can leave `main` only by a force push, which `AGENTS.md` forbids. `git revert -m 1` of the merge removes the files, not the history.
- Every commit of the old repository's `main` up to the import point becomes an ancestor of Crux `main`. SHAs that were never on that `main` do not resolve in Crux: unmerged pull request heads and company copy commits. They stay in the archived repository or the company systems.
- A framework change gives a new Crux version to every product and to other family repositories that pin Crux.
- Crux CI grows by the framework jobs. Until the CI consolidation change, the framework jobs run as reusable workflows called by the Crux CI gate, not through the one tier map. This is a temporary departure from [ADR-0009](0009-tiered-ci.md) R6, which the consolidation change ends. ADR-0009 is still Proposed, so the departure is from its proposed rule.
- More changes touch protected paths, and each needs its own approval.
- `templates/product/` no longer offers a Core-only starting point; a product that composes Core itself starts from the sample that receives the template's current example.

## Follow-up changes

Each is its own reviewed change.

1. Import the history and set up the layout, then rename every public and internal name by M3, and record the rules and names in `docs/naming-registry.md` with the one-line pointer in `CONTRIBUTING.md` (N9), retiring the `fwk` tag and recording the temporary exception of N8 (one pull request, separate commits, merged with a merge commit).
2. In crux-codesys, in one pull request, rename the five CMake variables of N8 and move the Crux pin to the merged Crux; this ends the temporary exception of N8.
3. Make `templates/product/app/` the framework-based starter image built by CI, converge the framework's two current image sources into it, and move the template's Core example to `samples/`.
4. Consolidate CI and tooling into the one tier map, which ends the ADR-0009 R6 departure.
5. Add the boundary checks B-1 to B-4.
6. Update the documents: architecture, composition interfaces, glossary and the framework guide.
7. Rename the Core names of N7 and register the other deviations.
8. Freeze the old repository, move its open issues, and archive it after the last product has moved.

## Decisions taken

The owner accepted M1 to M8 and N1 to N9 on 1 December 2026 in the Crux main session chat, with the words quoted in the [approval record](../history/adr-0032-record.md).

- M1 one repository, one module, one version; M2 the framework layout; M4 the framework interface category; M5 the amendment of ADR-0004 C1; M6 no aliases or compatibility header before the first tag; M8 the supersession of D3 and the architecture row: "나머지는 모두 동의하는데 ...".
- M7 import by merge commit only, which cannot be undone; archive only after the last product that pins the old repository has moved: the same words. The security policy kept as `docs/framework/security.md` until #654 merges: the owner's direction of the same day in that chat.
- M2 one starter image `templates/product/app/` with `src/main.c` and `src/app.c`, no `applications/` folder until a second image with a purpose name, MCUboot configuration in `templates/product/app/sysbuild/mcuboot/`, the template's Core example moved to `samples/`, `samples/` kept and no `examples/` folder; M3 the names, with N1 root `crux_`, N2 one registered area word per component with registered short forms (the relaxed rule), N3 app or framework by the first parameter, N4 `crux_framework_start()`, N5 internal names `crux_framework_` with no exception, N6 Kconfig and CMake names, N7 renames only for standard rules and real defects, with the guards and the test id registered only, N8 the crux-codesys rename with its pin move after the import, with a temporary exception until then ("통합 먼저"), N9 the registry and the `CONTRIBUTING.md` pointer (a protected-path edit, approved here for the import-and-rename change): "모두 확정".
