# Management API specification

[`openapi.yaml`](openapi.yaml) describes the management API for the first screens: session, attempt polling,
current user, own password change, status, configuration, network settings, reboot and security events. It lets the firmware and frontend
tracks work in parallel, and it depends on no framework.

**Change rule.** A change to the specification is one reviewed PR that the firmware and frontend tracks rebase
onto. Path parameters are part of this: if the server cannot serve them, they become query parameters in one
such change.

Lint it with `scripts/check-management-api.sh`, which needs the Node.js version pinned in
[`lint/package.json`](lint/package.json) and installs the locked tools outside the source tree. The rules
specific to Crux are in [`lint/spectral.yaml`](lint/spectral.yaml), and
`python3 -m unittest discover -s tests/management_api` checks that the lint rejects broken copies of the file.

Sources: the [access contract](../../docs/access-contract.md) and the [web contract](../../docs/web-contract.md).

Every JSON body has named examples for a mock server. A mock server sends the `x-crux-set-cookie` lines of an
example along with it, and those of a response with no body along with that response.
