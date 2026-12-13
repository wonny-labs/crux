# Declared test certificate

**Test only. Each build generates its own certificate and private key, and no private key is committed.** They give `native_sim` TLS tests a declared certificate. Whatever uses it names it in its results as the declared test certificate. The key sits unprotected in the build folder and in the image, so it protects nothing.

| File | What it holds |
| --- | --- |
| `test_tls_credentials.cmake` | `crux_test_tls_credentials(<target>)`, which runs the generator once per build and puts both folders below on the target's include path |
| `tls_test_credentials.py` | The generator, and `certificate_for()`, with which each host driver finds the certificate from the image path |
| `test_tls_credentials.h` | The DER form of the certificate and of its key, which the image loads from the build's include files |
| `other-ca.crt` | A certificate that did not sign the server's, with no key kept. A client that trusts only this one must refuse the server. |

The generator needs the `openssl` command, which the Dev Container and the CI runners have. It writes these files to `tls_test_credentials/` in the build folder, beside the `zephyr/` folder that holds `zephyr.exe`:

| Build file | What it holds |
| --- | --- |
| `test-server.crt` | Self-signed P-256 certificate, `CN=localhost`, SAN `DNS:localhost` and `IP:127.0.0.1`, `CA:TRUE`, for 100 years from the build. The host clients trust it. |
| `test-server.crt.inc` | Its DER form, as comma-separated bytes |
| `test-server.key.inc` | The DER form of its PKCS #8 private key, as comma-separated bytes. No PEM copy is kept. |

A pristine build generates a new key and certificate, so trust the `test-server.crt` of the build that made the image you run. A client that trusted an earlier build's certificate refuses the new image.

The CMake file of each image that includes these files refuses any board but `native_sim`, and so do the helper and the header.
