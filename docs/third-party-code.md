# Modifying third-party code in a product

This how-to is for a product team that must change code it does not own, such as Zephyr, a module or a vendor delivery.
It shows how to choose a route and how to carry the change on that route.
The `west crux-pins` output and the version forms are in the [Product Composition Guide](product-composition.md), and what was run is in its [Limits](product-composition.md#limits).

## Choose a route

Use settings or product code if they can do it. Otherwise choose the route by the kind of code. These routes are provisional. See [Limits](product-composition.md#limits).

```mermaid
flowchart TD
    A["Third-party code needs a change"] --> B{"Can settings or product code do it?"}
    B -->|Yes| C["Use Kconfig, Devicetree or product code"]
    B -->|No| D{"What kind of code is it?"}
    D -->|"Vendor source delivered to you"| E["Vendor branch in an internal repository"]
    D -->|"Commercial edition of a module Crux pins"| F["Different project name,<br/>Crux group off or original filtered out"]
    D -->|"Public upstream"| G{"Is it going into a release?"}
    G -->|Yes| H["Soft fork with tagged commits"]
    G -->|No| I["west patch, for a short-term development check"]
    D -->|"Binary-only delivery"| J["Internal git or west blobs,<br/>with a hash and a release record"]
    D -->|"May not enter the repository"| K["Outside the checkout,<br/>identified by a committed hash list"]
```

| Kind of code | Route | `west crux-pins` | What it costs |
| --- | --- | --- | --- |
| Vendor source delivered to you, not a public upstream | [Vendor branch](#vendor-branch) in an internal repository | `PRODUCT` | Each delivery is a merge, and a hash list to keep |
| Commercial edition of a module that Crux pins publicly | [Different project name](#commercial-editions) in the product manifest, with the Crux group off or the original filtered out | `PRODUCT` | The product tracks that edition itself |
| Public upstream the product must change, such as `zephyr` or `hal_nxp` | [Soft fork](#soft-forks) with tagged commits. Provisional until it is compared with patch files on a fresh workspace | `OVERRIDE` | SBOM identity, and the allowlist if the fork is `zephyr` |
| Binary-only delivery | Internal git or `west blobs`, with a hash and a release record | `PRODUCT` if in git | The `west blobs` HTTP fetcher passes no credentials. From Zephyr v4.5.0, a prebuilt library that a module declares is listed in the SBOM |
| Delivery that may not enter the repository | Keep it outside the checkout, identified by a committed hash list | Nothing | The build record does not cover it, so the release must record it separately |

## Vendor branch

Keep one upstream branch and one working branch per delivery line. [Vendor kits across repositories](vendor-kits.md) works through one kit with two lines, a module that compiles it and a product that pins one line. Import each delivery unmodified on its line's upstream branch, tag it and keep local changes as commits on the working branch. Merge each delivery into its line's working branch and pin the merge commit's SHA in `west.yml`.

A fix delivery for an older line stays on that line. On one linear upstream branch it would drag the current tree back. Use branch names that git allows beside each other, such as `upstream/1.x` and `work-1.x`, never `upstream/1.x` beside a branch `upstream`.

**Ref names (owner decision of 2 December 2026).** In a kit repository, received deliveries stay unmodified on branches `upstream/<line>` (the line is `1.x`, `2.x`) and annotated tags `upstream/<delivery>`, such as `upstream/1.x` and `upstream/1.0.0`. The repository name says which vendor; the refs do not. Consumers pin the commit SHA. `upstream/<delivery>` is a delivery exactly as received. A vendor addition that carries no version number is tagged `upstream/<delivery>-p<n>`, such as `upstream/1.0.0-p1`: `p<n>` is Crux's own counter, not a vendor patch number. Modified or patched states made by us are never tagged under `upstream/*`; they use the work tags. Do not add a Git remote named `upstream` to the kit repository: its remote-tracking refs would share names with the local `upstream/*` branches, and git warns that such names are ambiguous.

Standard: the shapes `upstream/<series>.x` and `upstream/<version>` follow Debian DEP-14, whose state is Candidate, and the default tag of git-buildpackage `import-orig`, `upstream/%(version)s`. Label: documented but optional. Sources read: [DEP-14](https://dep-team.pages.debian.net/deps/dep14/) and the [`gbp import-orig` manual](https://honk.sigxcpu.org/projects/git-buildpackage/manual-html/man.gbp.import.orig.html). Both are for Debian packaging, not general Git rules. `-p<n>` is a Crux convention (project-specific).

```sh
# The first delivery of line 1.x, in a new internal repository.
git switch -c upstream/1.x
# Unpack delivery 1.0.0 here, as received.
git add -A -f
git commit -m "upstream: import delivery 1.0.0"
git tag -a upstream/1.0.0 -m "delivery 1.0.0"
git switch -c work-1.x
# Commit local changes here, tagged as for a soft fork.

# A later delivery of that line. Removing the files first drops what the vendor dropped.
git switch upstream/1.x
git rm -rq .
# Unpack delivery 1.1.0 here, as received.
git add -A -f
git commit -m "upstream: import delivery 1.1.0"
git tag -a upstream/1.1.0 -m "delivery 1.1.0"
git switch work-1.x
git merge upstream/1.1.0

# A new line, from the delivery and the working branch before it.
git switch -c upstream/2.x upstream/1.1.0
git rm -rq .
# Unpack delivery 2.0.0 here, as received.
git add -A -f
git commit -m "upstream: import delivery 2.0.0"
git tag -a upstream/2.0.0 -m "delivery 2.0.0"
git switch -c work-2.x work-1.x
git merge upstream/2.0.0

# A fix delivery for line 1.x: the later-delivery steps again, on upstream/1.x and work-1.x only.
```

- **Durable refs.** Delivery tags stay. Each released SHA also gets a durable ref, as for a fork. Use a tag outside `upstream/*`, such as `work/1.0.1-acme1`, so that `git describe` below still names the delivery.
- **History of local commits.** `git log --no-merges upstream/1.1.0..HEAD`, naming the last delivery merged, lists them. A local commit stays listed after a later delivery absorbs it.
- **What is actually carried.** `git diff upstream/1.1.0 HEAD` states it, including what a conflict resolution changed.
- **Delivery identity.** The build record holds only the commit of each west project and names no delivery. `git describe --tags --match 'upstream/*' HEAD`, run in the project, names the last delivery merged, as in `upstream/1.1.0-2-g1a2b3c4`. The `2` counts commits since that tag, merges included, so it is not a count of local changes. `--abbrev=0` prints the tag alone. `release-manifest.json` must list, per vendor project, that delivery tag and the hash of its hash list.
- **SBOM.** A plain delivery appears in the SBOM only if it is a Zephyr module. That case was not built.
- **Import.** `-f` stops a `.gitignore` in the delivery from dropping files, but it also takes any stray file left in the directory, and line-ending settings can change what git stores. So check each delivery tag against its hash list.

Keep a hash list of each delivery as received, outside the upstream branch, so that the branch stays the delivery:

```sh
# In an empty directory, with delivery 1.1.0 unpacked as received.
find . -type f -exec sha256sum {} + | LC_ALL=C sort -k 2 > ../delivery-1.1.0.sha256
```

Then check the tag. Any output is a difference. A symlink in the delivery always shows as one, so check that by hand.

```sh
# In the repository. git cat-file gives the stored bytes, with no line-ending filter.
git -c core.quotePath=false ls-tree -r --name-only upstream/1.1.0 | while IFS= read -r file; do
    printf '%s  ./%s\n' "$(git cat-file blob "upstream/1.1.0:$file" | sha256sum | cut -d ' ' -f 1)" "$file"
done | LC_ALL=C sort -k 2 | diff - ../delivery-1.1.0.sha256
```

## Commercial editions

Give the edition a different project name, so that it reports `PRODUCT`.

- **Group or filter.** With the Crux group off, the original is inactive but still holds its path, and west rejects a second project on it. Use another path. To keep the path, or to enable the group for its other projects, filter the original out with `name-allowlist` on the Crux import.
- **Record.** The original gets no line of its own and the new name reports `PRODUCT`, with no stated reason. So list each replaced module in `release-manifest.json`.
- **Name.** Do not reuse the name unless the repository contains the commit Crux pins, because `west crux-pins` errors otherwise.
- **Licence.** A public edition's licence may not suit a closed product. For example, the public wolfSSL and wolfSSH are offered under GPL-3.0-or-later or a commercial licence, so check [their terms](../patches/zephyr/README.md#wolfssl-tls-socket-backend) before enabling `crux-secure-management`. The public Reliance Edge source is GPLv2 only, so check its licence in the same way before enabling `crux-reliance` in a product that distributes a binary.

## Soft forks

Tag each carried commit in its subject and add an `Upstream-Status` trailer.

| Tag | Meaning | Example trailer |
| --- | --- | --- |
| `[acme fromtree]` | Cherry-picked from upstream | `Upstream-Status: Backport abc123` |
| `[acme fromlist]` | Proposed upstream, not merged yet | `Upstream-Status: Submitted <link>` |
| `[acme noup]` | Not going upstream | `Upstream-Status: Inappropriate product-specific` |

Generate the carried-changes list from the fork:

```sh
git log --reverse --format='%h %s%n    %(trailers:key=Upstream-Status,valueonly)' v4.4.2..v4.4.2-acme3
```

- Pin a SHA in the manifest, with the tag in a comment.
- Keep a durable ref on each released fork SHA. `west update` fails on a SHA that no ref reaches.
- Declare the fork with `crux-override`, so that `west crux-pins` reports it with its reason.

The costs:

- Redefining `zephyr` drops Crux's Zephyr import, so the product restates the allowlist.
- A tag such as `v4.4.2-acme3` never gives the SBOM version or CPE. Only an exact `vX.Y.Z` tag does.
- An `ssh://` URL also loses the purl. Use `https://` URLs where possible, and see [SBOM](product-composition.md#sbom) for what a reduction must then remove.

## NXP code

Follow the `hal_nxp` revision that Zephyr's manifest pins. Do not mix in MCUXpresso SDK deliveries. A needed NXP fix goes into a `hal_nxp` fork as a cherry-pick. Which MCUXpresso release a `hal_nxp` revision corresponds to is not known.

## `west patch`

Use it for short-term development checks only. At Zephyr v4.4.2:

- Applying leaves the checkout modified, and a second apply fails. At v4.5.0 a second apply skips the patch and succeeds.
- The build record refuses the patched checkout.
- After `git am`, `west update` exits 0 and drops the patch, with only a git warning.
- The boot banner stays at the upstream version.
- There is no `reverse` subcommand. The subcommands are `apply`, `clean`, `gh-fetch` and `list`. v4.5.0 adds `reverse`.
- With `git apply`, a pin move that does not touch the file carried the diff across, and one that touches it failed.

This repository has one such patch, for an MCUboot with RAM load and serial recovery together: [zephyr/patches](../zephyr/patches/README.md).

## Sources replaced in this repository

This public repository replaces some Zephyr sources in the build without editing the Zephyr checkout, with the corrections in [patches/zephyr](../patches/zephyr/README.md). Five are single-file corrections: NXP ENET MDIO, Mbed TLS entropy, MMC cache flush, the HTTP header-phase deadline and the TCP initial sequence number, which every image that includes the Crux module gets when it has Zephyr's own TCP and `CONFIG_NET_TCP_ISN_RFC6528`. The sixth is the Settings File backend: for either Settings File selection of Configuration, `zephyr/settings_file.cmake` generates corrected copies of three Settings sources. For each, a script checks the original against the pinned Zephyr source and patches a temporary copy, and CMake replaces only those sources in the build. The HTTP correction also accepts the source of Zephyr v4.4.2, with its own patch, for the wolfSSL line that stays on that revision. This suits a few files. For anything larger, use the routes above.
