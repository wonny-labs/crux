# Packaged web assets: validation record

Status: record of the Host and `native_sim` results of [Issue #189](https://github.com/wonny-labs/crux/issues/189), dated 5 November 2026.
The current rules and limits are in [Packaged web assets](web-assets.md); this record is not their home.

## Scope of these results

Host and
`native_sim` evidence only, and the `native_sim` run of #189 is plain HTTP on loopback. Both examples were packaged and served over TLS to Chrome
in [the end-to-end record of #220](web-e2e-native.md). **Nothing here ran on a board, and #189's own image served no asset over TLS.** Every timing below is an emulated container's figure on a loaded machine, and says
nothing about a target.

## What exists

| Part | State | Evidence |
| --- | --- | --- |
| Packager, `components/web/tools/web_assets.py`: compress, hash, check, generate | Built | Python tests, run on a real Preact build |
| `crux_web_assets()` in `cmake/CruxWebAssets.cmake`, and its hand-off to `crux_web_routes()` | Built | Python tests with CMake, Host and `native_sim` builds |
| Handler and private asset table, `components/web/assets/` | Built | Host, `native_sim` |
| One public `GET` route per asset, `/` as a second route to `index.html` | Built | Host, `native_sim` |
| Reviewed-list entry `public GET @assets` for the generated routes | Built | Python tests, both builds |
| Budget: files, compressed total, largest asset from the response deadline | Built | Python tests, CMake build failure |
| Secret and device data check, with an optional deny list | Built, **pattern-based** | Python tests |
| Hash list for the SBOM | Built | Python tests, compared with the bytes the server sent on `native_sim` |
| Content policy setting, strict or inline styles | Built | Host, both values |
| Serving over TLS | **Not run by #189's image.** Same adapter as #185's image, which runs its suite over TLS. Packaged assets over TLS ran to Chrome: [#220](web-e2e-native.md#packaging-both-examples). | |
| Asset size and speed on RT1060 | **Not measured.** The declared client rate is a decision. | |
| Safari, Chrome, Firefox loading a packaged folder | **Not run by #189.** Chrome loaded both packaged examples over HTTPS in [#220](web-e2e-native.md). Safari and Edge were never run, and Firefox did not load a packaged folder over HTTPS here. | |
| Angular example folder | **Not packaged by #189.** Packaged in [#220](web-e2e-native.md#packaging-both-examples), under 3,000 ms and refused at 1,500 ms. Its size is from the [implementation design](plans/web-frontend-implementation.md#packaging-budget). | |
| CI running the `native_sim` image | **Added** as one step in `zephyr.yml`, shard `io`, beside `scripts/test-web.sh native`. The step exists in the merged `zephyr.yml`. | Merged |

## Acceptance criteria of #189

| # | Criterion | State | Evidence |
| --- | --- | --- | --- |
| 1 | Tests cover headers, encoding, the budget, a client disconnecting mid-asset and a missing folder | Met | Headers: `Web.assets_*` and the driver. Encoding: gunzip equals the file, in Python, and the server's bytes equal the listed hash. Budget: Python and a failing CMake build. Disconnect: `Web.assets_*` for the release of the resource, and the `native_sim` driver for a reset while the server is blocked in a send of a large asset. Missing folder: CMake configure fails. |
| 2 | A project serves its own folder by pointing to it, with no firmware logic change | Met | `tests/native/web_assets/src/main.c` holds no asset code. The folder and the policy are named in `CMakeLists.txt`, and the list of reviewed routes gains one line. |
| 3 | No public header or application contract exposes the asset table or its form | Met | The table and its header are in `components/web/assets/`, which no usage target includes. A test reads `include/` for the word, and checks the build files of the component. |
| 4 | A build with no web interface includes none of this | Met | Nothing in `components/web/CMakeLists.txt`, the Zephyr port or `zephyr/CMakeLists.txt` names it. The function adds its sources to the calling target only, and a test checks a build that does not call it. A web image with no `crux_web_assets` call holds none of it either. |
| 5 | The asset size and `CONFIG_CRUX_WEB_RESPONSE_DEADLINE_MS` are set together, and the budget states the largest asset that fits | Met | [Budget](web-assets.md#budget-and-the-response-deadline). The rate is a declared decision. |

## Measured on `native_sim`

Plain HTTP on loopback, the native socket offload, an emulated container on a loaded machine, and the shortened settings of
`tests/native/web_assets/prj.conf`: response deadline 1,500 ms, send timeout 500 ms, inactivity 3 s. The folder has six files, and the largest asset is
a 46,152-byte font of noise, which does not compress. The driver's bound for another client is the deadline plus 24 sends at the send timeout plus 1.5 s of slack, 15 s.

| Measurement | Result | Bound |
| --- | --- | --- |
| Each of six assets, one request | 4 to 14 ms. The 46 KB font took 14 ms. | None. Too small to test the stall bound. |
| Three clients, four rounds of every asset, in parallel | All 72 responses correct, **no `409`**, in 0.22 s | A `GET` completes in one server pass, so one resource per asset does not make two browsers collide |
| Every response against the hash list | The embedded bytes' SHA-256, and the gunzipped file's SHA-256, match the list for all six | |
| Reset after 1,866 bytes of the font, server blocked in a send | Another client waited 0.404 s behind the blocked server, and was served 5 ms after the reset. The font then came whole, twice. | The resource is free at once, by the server's release of a registered resource |
| A reader that stops, small send buffer, 46,152-byte font | Another client waited 1.898 s, then was served. The response was **cut after 10,633 bytes** and the connection closed. The font then came whole. | At most 15 s, and here the deadline of 1.5 s plus a send. **This is the cut of a slow client that the issue names.** |

The cut is the same path that #184 measured with a body of 8 MB. What is new here is that an asset of the size the budget allows reaches it, and only for a reader that stops or goes slower
than its buffers.

## Decisions for review

| # | Decision | Why | If changed |
| --- | --- | --- | --- |
| 1 | The setting is `crux_web_assets(... STYLE strict\|inline)` in the composition's CMake, not a Kconfig symbol | The composition names the folder there, and no shared Kconfig file changes | A Kconfig choice that the function reads |
| 2 | Declared client rate 32,768 B/s, so the largest asset is 98,304 B at 3 s | Nothing measures an honest client | Measure on RT1060 in #197 and set the rate |
| 3 | Defaults of 32 files and 393,216 bytes | See above | Per product, by argument |
| 4 | gzip at level 9, and only when it is smaller | Every current browser reads it, the Preact example is measured the same way, and no library is needed. Brotli would save more but needs a package. | Add `br` as a second encoding, which needs `Accept-Encoding` captured |
| 5 | Assets are always sent encoded, whatever the client's `Accept-Encoding` | The server captures seven headers, and none of them is that one. A client that cannot read gzip, such as `curl` without `--compressed`, gets bytes it must decode. | Capture the header, and store both forms |
| 6 | Public routes of the bundle are one reviewed entry, `public GET @assets` | The set changes with every frontend build | One entry for each asset |
| 7 | Cache by file name: a fingerprint is immutable for a year, everything else `no-cache` | No revalidation exists on the server | An option to name which files are immutable |
| 8 | A fixed list of served types, with `.map` and `.wasm` refused | A source map exposes source, and WebAssembly needs a weaker script policy | Add a type with its own review |
| 9 | The secret check is a short list of shapes plus a deny list | A broader pattern, such as `password =`, would fail ordinary login screens | Product patterns in the deny list |
| 10 | The packager errors on a hidden file, an empty file, a symbolic link, an unreadable folder and a path under `/api` rather than skipping them | A silent skip hides what a build does not ship, and an exact resource under `/api` would answer in front of an API route | A skip list |
| 15 | A file that is already gzip, whatever its name, is served as it is with `Content-Encoding: gzip`, after it decodes cleanly as **one member with nothing after it** (up to and including 16 MiB, one byte more is refused) and its content is scanned. A second member or a trailing byte is an error, because a client decodes every member and the scan reads one. | Packing it again would double the size and break the file | Refuse them |
| 16 | In a Zephyr image `CONFIG_CRUX_WEB_RESPONSE_DEADLINE_MS` wins, and a different `RESPONSE_DEADLINE_MS` is an error | The budget must be sized for the deadline that runs | Warn and use the Kconfig value |
| 11 | No `ETag`, no `HEAD`, no range requests | The server answers a conditional request in full and `HEAD` with `405`, and the adapter's capture has no room | Later, with the capture |
| 12 | `base-uri 'self'` and `form-action 'self'` are in both policies | Angular's index has a base element, and a form may post to the API | Tighter when no framework needs them |
| 13 | A new check script and a new test runner, `scripts/test-web-assets.sh`, and `scripts/test-web.sh` is not touched | #281 edits that runner, so this avoids a conflict | Join the two |
| 14 | The generated source defines `CRUX_ASSETS_INLINE_STYLES`, not a `CRUX_WEB_` name | The route scan refuses a `#define` of a `CRUX_WEB_` name in a source of routes | |

## Limits and what was not tested

| Item | State |
| --- | --- |
| A response over TLS | Not run by this work. The adapter is the one #185 runs over TLS, and the `native_sim` image here uses plain HTTP. |
| A slow reader and a reset mid-asset, on `native_sim` | Run with the send buffer of one connection shrunk by a probe route of the test image, as on a small target, because loopback buffers otherwise take the whole asset and the server is never part-way. [Measured](#measured-on-native_sim). The probe is test code that depends on a private driver struct, as #184 declares. |
| RT1060 Flash, RAM and load time | Not measured. No board was used. |
| Real browsers | Not run by #189 against a packaged folder. Chrome ran both examples over HTTPS in [#220](web-e2e-native.md). |
| The Angular example | Not built or packaged by #189. Packaged in [#220](web-e2e-native.md#packaging-both-examples). |
| Brotli, `HEAD`, ranges, conditional requests | Not provided |
| A frontend that needs `'unsafe-eval'`, a nonce or an external origin | Cannot be served. That is the design. |
| Two files with one name that differ only in case, on a case-folding file system | Not testable on macOS, so the test skips there and runs on Linux |
