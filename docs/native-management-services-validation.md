# Every management service on `native_sim`: validation record

Status: record of the second part of [Issue #242](https://github.com/wonny-labs/crux/issues/242), delivered in [PR #291](https://github.com/wonny-labs/crux/pull/291), dated 6 November 2026.
The current rules and limits are in [Every management service on `native_sim`](native-management-services.md); this record is not their home.

## What is built, faked and untested

| Item | State | Evidence level |
| --- | --- | --- |
| One image with every management service: web, sessions, status, configuration, CLI, security events, file service, TLS certificate, network settings, and the packaged web folder | **Built**, `tests/native/management_services`, from `composition/services.cmake` beside `composition.cmake` | `native_sim`, both profiles: [results](#results) |
| PSA ports: Access, store, web sessions, TLS certificate | **Real**, the qualified providers: TF-PSA-Crypto on the Mbed profile, wolfPSA on the Wolf profile | Image check reads each from its source |
| Event providers of the command line and the file service | **Built here**, `crux_cli_security_events` and `crux_file_service_security_events`, [mapped](security-event-contract.md#from-the-command-line-and-file-service-ports) like the existing providers | Host against the recording fake, `native_sim` end to end |
| Network settings apply port | **No-op provider** of #287, `network_settings_no_apply.c`. Nothing is applied to an interface, and no Zephyr `net_if` port is written. | `native_sim` |
| Configuration and network saves | **No provider**: this image links no Configuration provider (decision C6). A configuration save reports `not_supported`, and a network change gets `501 not_supported`, as #281 and #287 define. | `native_sim` |
| Listener certificate | **The declared test certificate** of #263, as in #185's image. The TLS certificate module's own certificate is generated and checked, and **not handed to the listener**: see [how #242 relies on #284](native-management-services.md#open-decisions-about-the-tls-certificate). | Named in results |
| First account | **Declared test step**: serial provisioning called directly, in place of the console of #181 | Named in results |
| Command line transport | **Test transport**: `crux_cli_exec` on the serial channel into a buffer. The serial console over Crux Serial is not composed in this image; the [CLI contract](cli-contract.md) records the images that compose it. | `native_sim` |
| Entropy | **Test-only**, `fake_entropy_native_sim`. In any build of the services composition, a tripwire refuses it unless the image declares itself a `native_sim` test image. Other builds, such as #263's and #185's images, are outside its reach. | `native_sim`, [guards](native-management-services.md#entropy-guards) |
| Routes | **Exactly the components' routes**: 12 from three route sources, and the packaged folder. No test route. | Image check, driver |
| SSH, SFTP | **Not composed in this image**: not in the list of #242's services, and wolfSSH is not in it. [The integrated image](ssh-integrated-image.md) of #197 composes them with this one, as `tests/native/management_ssh`. | |
| Anything on RT1060-EVKB | **Not run, not compiled here** | |

## Mutations of the wiring

Each was applied, built for real on the Mbed profile, checked, and reverted, by a script kept out of the repository.
The Python rows hold the check itself to synthetic images, in `tests/build/test_composition_image.py`.

| Mutation | Caught by |
| --- | --- |
| A missing service: the file service's source left out | The link |
| A missing service, synthetic: each of the 14 entry points removed | Image check |
| A fake port: an apply port under `tests/` in place of the no-op provider | Image check: from test code, not its source |
| A fake port, synthetic: four service ports from their test fakes | Image check |
| The wrong PSA provider: the Mbed image checked as the Wolf profile | Image check |
| The wrong PSA provider, synthetic: PSA from wolfPSA in an Mbed image | Image check |
| Test entropy accepted on a non-test build: the image's test mark removed | Configuration fails, `services.cmake` |
| A test random generator, synthetic: three `subsys/random` sources | Image check |
| Route table: the network routes left out | Image check: two routes missing |
| Route table, synthetic: a test route added, a route moved to test code, a generated route that is not the folder's, a folder route outside this build's packager output | Image check |
| HTTP sections, synthetic: a raw `HTTP_RESOURCE_DEFINE` in the image's code, a resource of another HTTP service, a second HTTP service, no HTTP service | Image check, added after review |
| A service port missing, or from another component's source, for each of the 11 ports. Every listed service and port is named in the test. | Image check, added after review |
| Random, synthetic: a random entry point with no line information, a Wolf seed missing or from test code | Image check, added after review |
| The packaged folder left out | The build: the reviewed line `public GET @assets` has no route |
| The check itself: services skipped, routes skipped, random sources skipped, extra routes allowed, the test-code rule off | The Python suite, each |

## Results

Host, `native_sim` and physical evidence stay apart. No physical claim is made.

Run in the Dev Container image on `native_sim/native/64`, by `scripts/test-native-composition.sh mbed` and `wolf` at
`2d22c54`. The commits from `2d22c54` to `3edebd8` change only documents and retained evidence. The retained files do
not name their revision, and #263's evidence has the same gap. From now on, the driver writes `revision` and `dirty`
into every results file it writes, and any new retained results carry them. After review, the image check gained the
HTTP section, folder, random entry point and Wolf seed rules. The Mbed and Wolf runs that tested those rules are in
[after review](#after-review). Retained in
[`docs/evidence/native-services/`](evidence/native-services/). CI's `psa-crypto` workflow runs the Mbed mode, and so the
services image, with no workflow change. The Wolf profile is local only, as for #263 and #185.

| Check | Mbed profile | Wolf profile |
| --- | --- | --- |
| The services image builds, with every service and the profile's TLS stack and PSA provider | Yes, TF-PSA-Crypto and Mbed TLS | Yes, wolfPSA and the wolfSSL socket backend, on the patched copy of #185 |
| `check-composition-image.py --services`: 50 listed symbols from their sources, no test double, the random path, and exactly the 12 component routes and the folder's | Pass | Pass |
| The services' own cases, 17 a boot, on two boots of one disk | 34 of 34 | 34 of 34 |
| Web cases over HTTPS, TLS 1.3 `TLS_AES_128_GCM_SHA256`, the declared test certificate | 35 of 35 | 35 of 35 |
| A configuration update over HTTPS, and `security.events_emitted` before and after | 30 then 32 | 31 then 33 |
| TLS certificate module: generated at first boot through `psa_sign_hash`, and loaded at the second with the same fingerprint | Yes, on TF-PSA-Crypto | Yes, **on wolfPSA**, a run and not a qualification |
| OpenSSL 3.0.13 on that certificate: version 3, `ecdsa-with-SHA256`, P-256, `DNS:localhost, IP Address:127.0.0.1`, no expiry, self-signed verify for the server purpose, the device's fingerprint text | Pass | Pass |
| The existing parts of the mode, unchanged: the PSA ports on Twister, and the composition of #263 on three boots | Pass, 1 of 1 and three boots | Pass, 1 of 1 and three boots |
| Whole mode | 9 min 49 s | 11 min 9 s |

| Host check | Result |
| --- | --- |
| `ManagementProviders.events` with the two new providers, red on stubs that emit nothing, then green | Red: 250 checks, 29 failures. Green: 320 checks, 0 failures. |
| `tests/build/test_composition_image.py` | 24 tests pass. Five mutations of the check itself, each caught. |
| `check_cmake_guard.py`, with the services' three refusals and the C guard's five settings | Pass. Red first: the C guard's header did not exist. |
| `check-cli-boundary.py`, `check-credential-boundary.py`, `check-security-event-boundary.py`, `check-access-boundary.py`, `check-mgmt-services-boundary.py`, `check-web-routes.py`, `check-native-interfaces.py`, `check_docs.py` | Pass |
| clang-format 18 on every changed C file | Pass |
| The full Host presets, sanitizers and clang-tidy | **Not run locally.** CI's Host workflow runs them. |

Not run: `native_sim/native`, the 32-bit width; any browser; the serial console; a save provider; RT1060 compile of this
image; anything physical.

### After review

The review of `3edebd8` found the guard's scope overclaimed and gaps in the image check. Both modes ran again at `36b047f`,
which holds the stricter check and the driver's revision fields, and **both passed with a clean tree**. These results are
retained as additions in [`docs/evidence/native-services/after-review/`](evidence/native-services/after-review/), and each
results file names `36b047f` with `dirty: false`. The earlier set is unchanged.

| Check at `36b047f` | Mbed profile | Wolf profile |
| --- | --- | --- |
| `check-composition-image.py --services`, with the HTTP sections, folder output, random entry point and seed rules | Pass | Pass. `wc_GenerateSeed` comes from wolfCrypt's `random.c`. |
| The services' own cases, web cases, OpenSSL checks | 34, 35 and 7, all passing | The same |
| PSA ports on Twister, and #263's composition on three boots | Pass | Pass |
| Whole mode | 515 s | 849 s, including preparing the patched copy |

| Real mutation, built for real on the Mbed profile | Check of `3edebd8` | Check of `36b047f` |
| --- | --- | --- |
| A raw `HTTP_RESOURCE_DEFINE(probe_resource, crux_web_service, "/probe", ...)` in the image's `main.c` | **Passed it**: 12 component routes and no other | Refused: an HTTP resource that the route table did not generate |

The new Python cases ran red first against the check of `3edebd8`: 20 errors in 34 tests, before the check took the HTTP
sections and the build directory.

## Decisions for review

| # | Decision | Why | If changed |
| --- | --- | --- | --- |
| 1 | The services compose in a second CMake function, `services.cmake`, beside #263's, and the base composition takes the network settings entries only under `CRUX_NATIVE_MANAGEMENT_SERVICES` | The images of #185, #186 and #263 keep their exact role table and configuration table | One function for all |
| 2 | The listener keeps the declared test certificate, and the TLS certificate module's material is not registered with it | Decision B of #284 is open, and #185's image does the same | Register it once B is accepted |
| 3 | The event providers of the command line and the file service are new component targets, mapped onto existing identifiers and fields | An image with either service does not link without one, and #263 added its providers the same way. No identifier or field is added. | A different mapping, by the owner |
| 4 | `file.recovery_needed` is `FAILED`, and `file.storage_failed` is `LIMIT` for a full medium | The contract gave no result for them. The record's result follows what happened, as for `credential.*`. | Per the owner |
| 5 | The file service's records carry the area as subject and never a file name | A file name is client input, and the port's own comment keeps refused names out | |
| 6 | Permissions `file.read`, `file.write` and `tls.manage` are added to the composition's roles only in the services image | The file area and the certificate need them, and the other images stay unchanged | |
| 7 | In any build of the services composition, a tripwire refuses test entropy unless the image declares itself a `native_sim` test image, and refuses Zephyr's test random generator outright. The PSA ports' own guards stay what stops a board. | The task asks for a guard on a non-test build, and `native_sim` has no other entropy driver | A product composition sets neither |
| 8 | The command line runs through `crux_cli_exec` on a test transport | The CLI's own checks are what #242 needs. The serial console on a UART emulator is tested in `tests/native/cli_console` instead | Compose the console in this image |
| 9 | The checks join the existing family: `check-composition-image.py --services`, `scripts/test-native-composition.sh` mbed and wolf, `check_cmake_guard.py`, `tests/build/test_composition_image.py`, `tests/management_providers` | The task asks for it, and CI's PSA workflow already runs `test-native-composition.sh mbed`, so no workflow changes | |
| 10 | The image reuses #185's offload FIN fix copy | Without it a client that closes TCP without `close_notify` spins the Mbed server | Drop it when the driver is fixed upstream |
| 11 | The follow-ups of the re-check on #242 are done in the documents: the clock exception in the access contract, the CPU share, the iteration mutation, and the composition directory's exemption | Small, and in documents that #242 already edits | |
