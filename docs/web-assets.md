# Packaged web assets

This page is the reference for a product developer who serves a frontend from firmware with `crux_web_assets()`.
It gives the arguments, the checks, the headers, the routes, the size budget and the limits.
A product builds its frontend with any tool and names the built folder in its firmware composition; the firmware build needs no Node.js.

**Physical verification: none.**
Asset size, speed, Flash and RAM use on RT1060 are not measured, and no `native_sim` timing says anything about a target.
The design follows decisions W12, W13 and W16 of the [web frontend design](plans/web-frontend-foundation-design.md): one registered resource per asset, a product-owned interface, and firmware-embedded assets only.
The test results and review decisions are in the [validation record](web-assets-validation.md).
The browser runs of both packaged examples over HTTPS are in [the examples end to end](web-e2e-native.md).

## What a project writes

```cmake
target_link_libraries(app PRIVATE crux::web)   # the product's own routes and the packaged sources use <crux/web.h>
crux_web_assets(app FOLDER ${CMAKE_SOURCE_DIR}/web/dist)      # strict content policy, the default
crux_web_routes(app SOURCES src/routes.c ZEPHYR_RESOURCES REVIEWED reviewed-routes.txt)
```

```text
# reviewed-routes.txt: one line covers every route of the packaged folder
public GET @assets
```

| Argument | Meaning | Default |
| --- | --- | --- |
| `FOLDER` | The built folder. A missing folder, or one with no `index.html`, **fails to configure**. | Required |
| `STYLE` | `strict`, or `inline` for a framework that injects styles at run time. No other value, and no policy string. It is a CMake argument, not a Kconfig symbol. | `strict` |
| `RESPONSE_DEADLINE_MS` | Sizes the largest asset. In a Zephyr image it is `CONFIG_CRUX_WEB_RESPONSE_DEADLINE_MS`, and **a different value here fails to configure**, so the budget is always sized for the deadline the image runs. | The Kconfig value, required elsewhere |
| `CLIENT_RATE` | Slowest honest client, in bytes a second, that the deadline is sized for | 32,768 |
| `MAX_FILES`, `MAX_TOTAL_BYTES` | The budget | 32 files, 393,216 compressed bytes |
| `DENY_STRINGS` | A file of strings, one per line, that may not appear in any file | None |

`crux_web_assets()` must come before `crux_web_routes()` for the same target, and says so when it does not.
After the build, `<build>/crux_web_assets/<target>/crux-web-assets.json` is the [hash list](#the-hash-list-for-the-sbom).
Building the target `crux_web_assets_<target>` alone packages and checks the folder.
The target properties `CRUX_WEB_ASSETS_SOURCE` and `CRUX_WEB_ASSETS_HASH_LIST` name the files.
A build that does not call `crux_web_assets()` includes none of this.

## How it fits together

```mermaid
flowchart LR
    subgraph product["Product"]
        tool["Any frontend tool"] --> folder["Built folder<br/>index.html at its top"]
        cmake["CMakeLists.txt<br/>crux_web_assets(app FOLDER ...)"]
    end
    subgraph build["Firmware build, no Node.js"]
        packager["web_assets.py<br/>checks, gzip, SHA-256, budget"]
        source["crux_web_assets.c<br/>data, private table,<br/>one CRUX_WEB_ROUTE each"]
        list["crux-web-assets.json<br/>hash list, SBOM input"]
        routes["web_routes.py<br/>route table, one resource each,<br/>review list check"]
    end
    subgraph image["Firmware image"]
        resources["Registered resources<br/>/ , /index.html, /app.js ..."]
        handler["crux_web_assets_serve<br/>public GET"]
        adapter["Adapter<br/>pieces, deadline"]
    end
    folder --> packager
    cmake --> packager
    packager -- "fails the build on a budget,<br/>a secret, an unusable name" --> source
    packager --> list
    source --> routes
    routes --> resources
    resources --> handler
    handler -- "respond_static, headers per asset" --> adapter
    adapter --> browser["Browser<br/>hash routing, no deep link"]
```

The asset table and its header are private to `components/web/assets/`: no public header or application contract exposes them.

A request for an asset runs through the same core as an API route.
The whole path is compared with the route table first, so `/index.html/x` gets the core's JSON `404`, and a path with no resource gets the server's plain `404`.
There is no fallback to `index.html`, because the interface uses hash routing.

```mermaid
sequenceDiagram
    participant B as Browser
    participant S as Server thread
    participant C as Core
    participant H as crux_web_assets_serve
    B->>S: GET /app-Ab12Cd34.js
    S->>S: exact pass finds the asset's own resource
    S->>C: first callback
    C->>C: whole path against the table, public so no session lookup
    C->>H: handler, context is the asset's table entry
    H-->>C: respond_static: status 200, headers, embedded bytes
    loop 1 KiB pieces until the response deadline
        C-->>S: next piece
        S-->>B: chunk
    end
    Note over S,B: A reader that stops is cut at the deadline or at a send that cannot finish.<br/>A reset releases the resource at once.
```

## Checks of the folder

All checks are reported in one run, and a failed run writes nothing.
The packager refuses a problem rather than skipping the file, because a silent skip hides what a build does not ship.

| Check | Why | Refused |
| --- | --- | --- |
| `index.html` at the top | `/` serves it | A folder with only a nested one |
| A path of letters, digits and `.` `_` `~` `-`, at most 128 bytes | The server compares a path without decoding it, and its URL buffer is 255 bytes | A space, `%`, `;`, `@`, non-ASCII, a long path |
| No hidden file or folder | A built folder needs none: `.DS_Store`, `.git`, `.env` | Any segment starting with `.` |
| A known type only | Each asset needs a `Content-Type`, and none is guessed | `.map`, `.pem`, `.crt`, `.env`, `.md`, `.wasm`, no extension |
| No symbolic link | It could reach outside the folder | A link to a file or folder |
| A folder that can be read | An unreadable subfolder would be left out without a word | A folder the build cannot open, reported with its path |
| Nothing at `/api` or under it | An exact resource there would answer, with a plain `405`, in front of an API route with a path parameter | `api/v1/users/admin.json` |
| No empty file | A zero-length array is not C, and an empty script is a mistake | An empty file |
| No two paths differing only in case | The two server stacks compare differently | `Readme.txt` and `README.txt` |
| Secret and device data patterns | The bundle is public | Below |
| Deny list | A product's own list: a serial number, a test password | A listed string in any file, text or binary |
| File count, compressed total, largest asset | [Budget](#budget-and-the-response-deadline) | |

The served types are `html`, `js`, `mjs`, `css`, `json`, `webmanifest`, `txt`, `svg`, `png`, `jpg`, `jpeg`, `gif`, `webp`, `avif`, `ico`, `woff` and `woff2`.
A source map is refused because it exposes source.
WebAssembly is refused because running it needs `'wasm-unsafe-eval'` in the script policy, which stays `'self'`.

| Pattern, in text files | Label in the message |
| --- | --- |
| `-----BEGIN ... PRIVATE KEY-----` | a PEM private key |
| `-----BEGIN CERTIFICATE-----` and any other `-----BEGIN` block | a PEM certificate, a PEM block |
| `AKIA` and 16 capitals or digits | a cloud access key |
| `ghp_`, `gho_`, `ghu_`, `ghs_`, `ghr_`, `github_pat_` | a code host token |
| `xoxb-`, `xoxa-`, `xoxp-`, `xoxr-`, `xoxs-` | a chat token |
| `eyJ...` `.` `eyJ...` `.` signature | a signed token |
| Six hex pairs joined by `:` or `-` | a hardware address |

**This check finds shapes, not secrets.**
It cannot see a password in prose, a serial number, a key in another form, or a certificate that a product embeds by choice.
Put what is device data for your product in the deny list.
The message names the file and the label and never repeats the match.
The ordinary words `password`, `token` and `secret` pass, because a login screen holds them.

A file that is already gzip, whatever its name, is served as it is with `Content-Encoding: gzip`.
It must decode as **one member with nothing after it**, up to and including 16 MiB, and its content is scanned.
A second member or a trailing byte is an error, because a client decodes every member and the scan reads one.

## What each asset carries

| Header | Value | Why |
| --- | --- | --- |
| `Content-Type` | From the extension, `charset=utf-8` for text | No sniffing |
| `Content-Encoding` | `gzip` (level 9), only when gzip made the file smaller | An image of noise is stored as it is |
| `Cache-Control` | `max-age=31536000, immutable` when the file name holds a content hash, otherwise `no-cache` | See below |
| `Content-Security-Policy` | One of two fixed values, below | W12 and the Angular finding |
| `X-Content-Type-Options` | `nosniff` | |
| `Referrer-Policy` | `no-referrer` | The same as the core's own responses |

That is five or six headers; the server adds `Transfer-Encoding: chunked`, and its cap is 11.
Each asset has its own header list in read-only data, so no shared buffer holds one between pieces.
Assets are always sent encoded, whatever the client's `Accept-Encoding`, because the server does not capture that header.
A client that cannot read gzip, such as `curl` without `--compressed`, gets bytes that it must decode.

| Policy | `STYLE` | Value |
| --- | --- | --- |
| Strict | `strict` | `default-src 'self'; script-src 'self'; style-src 'self'; base-uri 'self'; form-action 'self'; frame-ancestors 'none'` |
| Inline styles allowed | `inline` | The same with `style-src 'self' 'unsafe-inline'` |

Scripts stay `'self'` and `frame-ancestors 'none'` stays in both.
`base-uri 'self'` and `form-action 'self'` are in both because Angular's index has a base element and a form may post to the API.
The packager takes no policy text: `--style` takes two values, and the text is in one private header.
Tests in C and Python compare both values with literal strings, so an added source such as `data:` fails them.
Choosing `inline` weakens style injection only, which can still restyle a page to mislead a user; **record that choice in your project**.
The core's own JSON responses keep their policy, `default-src 'self'; frame-ancestors 'none'`.

**Cache.** The server has no conditional requests, so `no-cache` costs a full download on every load.
It is the safe side for a file whose name does not change when its content does.
A name counts as fingerprinted when its last `-` or `.` part, before the extension, is 8 to 32 letters, digits or underscores and holds a capital or a digit: `app.ZB34W522.js` and `index-DiwrgTda.js` do, `bootstrap.min.js`, `main-bundle.js` and `my-long-name.js` do not.
A hash that itself holds a hyphen is read short and stays `no-cache`, which is safe.
The hash list shows each asset's class.

## Routes and review

| Route | Method | Access | Resource |
| --- | --- | --- | --- |
| `/` | `GET` | Public | One, for the same data as `/index.html` |
| Each file's path | `GET` | Public | One each, fixed path, no wildcard |
| Anything else | | | The server's plain `404`, or its plain `405` for another method |

Assets are public because a browser must load them before login, so **the whole bundle is public**.
The set of assets changes with every frontend build, so the reviewed list holds one entry, `public GET @assets`, and the content is reviewed by the packager's checks and its hash list.
The entry is required when a bundle exists, and refused as stale when it does not.
Session and permission routes of the same image are listed and reviewed one by one.

These rules keep the entry from covering more:

- `crux_web_routes()` reads a bundle only from the source that `crux_web_assets()` set and marked with a private property, and stops the configure when the source property is set any other way. This guard is for mistakes: a project that sets both properties by hand is not stopped.
- `web_routes.py` accepts a source as a bundle only if it is **byte for byte what the packager writes**. `components/web/tools/web_assets_form.py` holds the one form: `web_routes.py` reads the policy choice, each asset's path and its bytes from the file, renders the source again and refuses any difference, including line ends, trailing space, an extra statement or a route that does not match its asset.
- Each route must also be a public `GET` of a fixed path outside `/api`, in the plain `CRUX_WEB_ROUTE` form, named `crux_web_asset_route_*`, with the handler `crux_web_assets_serve` and an element of `crux_web_asset_table` as its context. So a bundle can serve bytes at a public path and cannot run another handler.

The generated source defines `CRUX_ASSETS_INLINE_STYLES`, not a `CRUX_WEB_` name, because the route scan refuses a `#define` of a `CRUX_WEB_` name in a source of routes.

What these rules cannot stop:

- A hand-made bundle in the packager's exact form chooses its data bytes, its style choice and **its set of asset paths**, and the packager's folder checks do not apply to it. Review what such a bundle serves in the project that makes it.
- No scan sees how the compiler is run. Compile definitions, include paths that put another `web_assets_internal.h` first, and private properties set by hand are caught only by reviewing the project's CMake composition. The reviewed entry means that the bundle came through `crux_web_assets()`, not that a hostile build was stopped.

## Budget and the response deadline

The server sends one response on its single thread, in 1 KiB pieces, and checks `CONFIG_CRUX_WEB_RESPONSE_DEADLINE_MS` only between pieces.
While it runs, no other client is served.
So the largest asset is sized from the deadline and a declared rate:

**largest asset, in compressed bytes = declared client rate x response deadline**

| Deadline | At 32,768 bytes a second (the default) | At 16,384 |
| --- | --- | --- |
| 1,500 ms (the `native_sim` images) | 49,152 | 24,576 |
| 3,000 ms (the default) | **98,304** | 49,152 |
| 5,000 ms | 163,840 | 81,920 |
| 10,000 ms | 327,680 | 163,840 |

The packager prints this.
An asset over it fails the build, which names the asset, its size and both numbers.
The number is bytes served, which for a gzip asset is the compressed size.

| Default | Reason |
| --- | --- |
| Client rate 32,768 B/s (256 kbit/s) | **A decision, not a measurement.** It is a poor but working link, and a real browser on a local network is far faster. A product measures its own and sets the argument. |
| Deadline 3,000 ms | The web adapter's default |
| 32 files | Browsers open several connections and the server has three clients |
| 393,216 compressed bytes | A budget for Flash use, not a server limit. RT1060 Flash use is not measured. |

The Preact example fits the defaults with room to spare.
The Angular example fits them with little to spare and does not fit 1,500 ms ([packaging both examples](web-e2e-native.md#packaging-both-examples)).

**RAM.** The data stays in Flash.
Each asset is a registered resource whose detail struct is writable, about 1 to 2 KB for 32 files, by estimate and not measured; the route table and resource descriptors are read-only data on top.

What a slow client costs the others is in [the slow reader bound](web-contract.md#the-slow-reader-bound), and over TLS in the [HTTPS composition](https-composition.md#the-conformance-suite-over-tls).
Raising the response deadline raises that stall by the same amount, and the largest asset with it.

## The hash list, for the SBOM

`crux-web-assets.json` holds, for each asset in path order, its path and file, type, encoding, cache class, the size and SHA-256 of the file, and the size and SHA-256 of the embedded bytes, with the style, the budget and the totals.
It holds no file content and no timestamp, so the same folder gives the same list (and the same gzip bytes with one Python and zlib).
The CycloneDX record of production packages comes from `npm run sbom`, and a product joins the two.
The embedded bytes are in the signed firmware image, so the list also lets an image be checked against its folder.

## Limits

| Limit | Detail |
| --- | --- |
| RT1060 | Flash, RAM and load time are not measured |
| Browsers | Chrome loads both packaged examples over HTTPS. Safari and Edge have no run, and Firefox has no run on a packaged folder over HTTPS. |
| `native_sim` asset image | `tests/native/web_assets` uses plain HTTP. Its slow-reader and reset cases shrink one connection's send buffer with a probe route, which is test code that depends on a private driver struct. |
| Not provided | Brotli, `ETag`, `HEAD`, range and conditional requests |
| Cannot be served | A frontend that needs `'unsafe-eval'`, a nonce or an external origin. That is the design. |
| Case-folding file systems | Two files that differ only in case cannot be tested on macOS; the test runs on Linux |

## Tests

| Command | Level | Covers |
| --- | --- | --- |
| `python3 -m unittest tests/build/test_web_assets.py` | Python, with CMake | Packager: encoding, hashes, headers, policy, routes, review list, budget, folder and name checks, secrets, boundaries, the CMake function |
| `scripts/test-web-assets.sh host` | Host | The above, `Web.assets_strict` and `Web.assets_inline` under the debug and sanitizer presets, clang-tidy, route review and boundary checks. The Host suites send a response whole on a fake transport. |
| `scripts/test-web-assets.sh native` | `native_sim` | `tests/native/web_assets`: the real server and adapter, a packaged folder and a driver that resets a connection part-way through a large asset. In `zephyr.yml`, shard `io`. |

The `Web.assets_*` suites and the Python tests are also in the full Host build and in `unittest discover tests/build`.
