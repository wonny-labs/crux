# Framework threat model

This page lists the assets, interfaces and threats of the [framework](framework.md) and its base image, and says which points of Annex I of the EU Cyber Resilience Act apply, with the reason.
It serves requirements H1 and MIN1 of the [specification](framework-spec.md#2-requirements), which holds the requirements and criteria that the mitigations name.
A product extends this page with its own assets, interfaces and threats (section 6).
The source labels follow [specification section 1](framework-spec.md#1-scope-and-conventions).

## 1. Scope and assumptions

- The scope is the framework module, its application interface (specification section 3) and the base image at the Crux pin, on the reference board configuration.
- The application template (specification section 7.5) is outside the scope: a copy of it is product code, which the product's extension covers (section 6).
- The network that reaches device management is untrusted.
- Physical access to the serial port, the medium and the debug port is part of the trust model: a person with it is treated as a possible attacker, and the product decides the physical protection (D16, SEC9).
- The application runs in the same image with no memory isolation from the framework (specification section 7.4), so it is trusted code.
- Image signing, the boot loader and the update path come from Crux's secure boot work (D7).
- The threat categories follow STRIDE (not read): spoofing, tampering, repudiation, information disclosure, denial of service and elevation of privilege.

## 2. Assets

| Asset | Where | Needs |
|---|---|---|
| Account credentials: password verifiers and public keys | Crux credential store on the volume | Integrity, confidentiality |
| Device identity: TLS key and certificate | Crux credential store | Confidentiality of the key, integrity |
| SSH host key (an image with SSH) | Crux credential store | Confidentiality, integrity |
| Configuration: framework and application parameters | Settings file on the volume in an image with a Settings File selection, which the framework makes ready (C22); in RAM only in an image without one, such as the FatFs board images (C4) | Integrity |
| Application data | Application data root on the volume | Defined by the product |
| Uploaded files, signed images included (an image with the file area) | [File area](../capabilities.md#file-area): directory `update` on the volume | Integrity; confidentiality as the product defines |
| Log files (an image with `CONFIG_CRUX_FRAMEWORK_LOG_FILE`) | [Directory `log`](../capabilities.md#log-files) on the volume | Confidentiality: they hold account names, network addresses and whatever the product logs; availability |
| Crash records (an image with `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP`; as files with `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE`) | Retained on-chip RAM; [directory `crash`](../crash-dump.md#store-the-record-as-files) on the volume | Confidentiality: a dump holds any data of the thread that failed, passwords and keys included |
| Security events | Crux RAM ring and the log; storage when persisted (L1) | Integrity, availability |
| Retained record and boot counter | Retained on-chip RAM | Integrity |
| Firmware image and its state | Image slots; Crux secure boot work | Integrity, authenticity |
| Update attempt record: slot, version and whether the test boot was requested (an image with the update commands) | [Partition of its own](../../update-agent-contract.md#zephyr-providers), outside every file system volume | Integrity, availability |
| Reset record: the last factory reset or full erase, what started it and its result (an image with its partition) | [Partition of its own](framework-spec.md#57-reset-record), outside the volume | Integrity, availability |
| Stored minimum of the optional security counter (an image with `CONFIG_CRUX_UPDATE_AGENT_COUNTER`) | The [counter store](../../update-agent-contract.md#zephyr-providers) of the composition | Integrity, availability |
| Device function and outputs | Application; output safe state | Availability |
| Wall time | Crux Time, set from SNTP | Integrity |
| Log messages sent to a syslog server (an image that starts [remote syslog](../../logging-contract.md#remote-syslog)) | A queue in RAM, the connection and the server | Confidentiality: the lines of security events hold account names and network addresses; availability |

Data minimisation (MIN1): the framework stores only the assets above.
The personal data among them are account names and the source network addresses in security events, and what of them the log files and the crash records hold.
The product assesses what its uploaded files hold.

## 3. Interfaces

| Interface | Direction | Reached by | Protection |
|---|---|---|---|
| HTTPS web management | Inbound | The network | TLS (SEC7); an Access session on every route except the login, its attempt result and static sign-in assets (SEC4) |
| Serial command line | Inbound | Physical access to the console UART | An Access login on every command except the login and first-account setup (SEC4) |
| SSH command line and SFTP (build option) | Inbound | The network | SSH on the Wolf profile, or beside web management on Mbed TLS (Experimental, C7); an Access login with a password or a registered key for every session (SEC4); SFTP serves the file area `update`, on its own root, with read and write permissions by role, with log files the read-only area `log`, with `log.read`, and with stored crash records the read-only area `crash`, with `access.manage` |
| SNTP client | Outbound | The configured time servers | None: SNTP is unauthenticated |
| Address resolution (ARP) | Both | The local network | None |
| DHCP client (off in the reference configuration) | Both | The local network | None. With Crux's network settings a lease sets only the address, netmask and gateway; the build refuses time, name and log servers from it. On a second interface it sets no gateway, and a lease in the network of the other interface is given up |
| DNS client (only when the time server is given by name) | Outbound | The configured DNS server | None |
| Remote syslog (Crux option, Experimental, off by default; the application starts it, not the framework) | Outbound | The one configured server | TLS 1.3 or 1.2 with AES-GCM, and a check of the server by certificate fingerprint or by authority and name; never clear text |
| ICMP echo (ping) | Inbound | The network | None: Zephyr answers, and the answer holds only what the sender sent |
| Second network interface (build option) | Both | The second network | Connections to the ports of HTTPS management and SSH are dropped there unless `CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_MANAGEMENT` allows them; no forwarding between the interfaces ([second network port](../capabilities.md#second-network-port)) |
| Removable medium (reference board) | Physical | A person who removes the card | Crux credential store tag and device binding (SEC9) |
| Debug port | Physical | A person at the board | Product lockdown, recorded in the product security documentation (H2) |
| Update path | Inbound | Open (D17) | Image signature checked by the boot loader (D7); security counter (U1) |
| Update commands (build option, Experimental, off by default) | Inbound | Serial command line; also SSH in an image with both | An Access login and the permission `update.install`, or `update.read` for the status; the update agent checks the image's digest and signature before it writes a slot |
| File area without SFTP (build option) | In the image | The update commands and the product's commands | The permissions `file.read` and `file.write` by role; size limits |
| Log file commands (`log status`, `log file`) | Inbound | Serial command line; also SSH in an image with both | An Access login; the status read permission for the status and `access.manage` for a change or a removal, which leaves a security event |
| Application interface | In the image | Application code | None: trusted code; the framework accepts registrations only inside `init` and only through the context it gave |
| Application control commands (`application stop`, `application start`) | Inbound | Serial command line | An Access login and the permission `system.reboot` (SEC4) |
| Application status items and parameter table | Inbound, through web management and the serial command line | Sessions | The read and write permissions that the application names for each item and parameter, which Crux requires (SEC4) |
| Application data root (File root 3, directory `state`) | In the image | Application code | Crux File confines access to the root and refuses growth beyond its byte limit (`CONFIG_CRUX_FRAMEWORK_APP_ROOT_MAX_BYTES`, [C15](framework-platform-gaps.md#c15-size-limit-of-the-application-data-root)) |
| Factory reset command (`factory reset`) | Inbound | Serial command line | An Access login and the permission `access.manage` (SEC2, SEC4); a session without it does not see the command |
| Reset input (an image with `CONFIG_CRUX_FRAMEWORK_RESET_INPUT`) | Physical | A person at the device, without a login | Read only while the device starts; a hold and a release in time; the product decides who reaches it (specification section 5.3) |
| Crux service thread progress | In the image | Crux service threads, the SSH listener for all SSH connections, and the update agent | None: Crux code calls the framework's progress function, which only feeds task watchdog channels, sets flags for the alarm of SSH and marks a running update ([C8](framework-platform-gaps.md#c8-crux-service-threads-and-supervision)) |

Outbound traffic inventory (MIN1): in the reference configuration, the base image sends SNTP queries to the configured time server and ARP on the local network, and opens no other outbound connection.
DHCP is off there, and a build that turns it on adds DHCP traffic.
DNS queries occur only when the time server is given by name, which needs a DNS resolver in the image.
Remote syslog is not in the base image; an application that starts it adds one TLS connection to the server that it names.
Criterion 46 checks this inventory.

## 4. Threats

Status says where each mitigation stands: at the pin (Crux provides it), Crux `main`, Planned in Crux, Crux change needed, specified (these pages specify it, not yet implemented), implemented (this repository implements it, with `native_sim` evidence and no board run) or product (the product provides it).

Each network interface of section 3 is covered by these rows:

| Network interface | Rows |
|---|---|
| HTTPS web management | 1 to 5, 9, 17 |
| SSH command line and SFTP | 9, 31 to 37, 43 |
| SNTP and DNS clients | 10 |
| ARP and DHCP client | 9, 41 |
| Remote syslog | 38 to 40 |
| Second network interface | 9, 41, 42; with `CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_MANAGEMENT` also the rows of HTTPS web management and of SSH |
| ICMP echo | 9 only: it changes nothing on the device and gives no data, so a flood is its only threat here |

| # | Target | Threat | Category | Mitigation | Residual risk | Status |
|---|---|---|---|---|---|---|
| 1 | Web, serial | Password guessing | Spoofing | Crux Access login delay per source and per name, with events (SEC5); the storage scenario shows the delay and the events on both interfaces (criterion 43) | A flood from many sources can keep network login delayed up to the cap | Implemented |
| 2 | Web, serial | A route or command that skips authentication or its permission | Elevation | Mandatory access class per route, login on every command, and the permission that a route or command names (SEC4) | The checks of a session without a route's or command's permission follow the delivery stage of that route or command (criterion 34) | At the pin |
| 3 | Web | Session theft or cross-site request forgery | Spoofing | Crux web session CSRF and Origin rules; idle and absolute session limits; TLS (SEC7) | — | At the pin |
| 4 | Web | Eavesdropping or protocol downgrade | Disclosure, tampering | TLS 1.3 alone on the Crux listener at the pin (SEC7) | — | At the pin |
| 5 | Web | Certificate substitution at the first connection | Spoofing | Fingerprint check at first enrolment (specification section 6.2) | An operator who skips the check | Specified |
| 6 | Medium | Card removed and read | Disclosure | Product record (SEC9) | The Crux store is not confidential against the medium and the chip ID ([C19](framework-platform-gaps.md#c19-credential-store-at-rest)) | Product |
| 7 | Medium | Card blanked, replaced or rolled back | Tampering, elevation | A store from another device reads unusable; first-account setup is offered only on the serial command line (SEC1) | A blanked store reopens first-account setup to a person who also reaches the serial port, and a rollback to an older copy of the store is not detected (C19) | At the pin |
| 8 | Update path | Malicious or older image | Tampering | Boot loader signature check (Crux's secure boot work), security counter (the anti-rollback requirement of the [update section of the framework specification](framework-spec.md#61-update-d7)), health-gated confirmation | The update agent's security counter check is experimental, off by default, and on a board only a build-only test image has a counter store for it (see the [gap on the security counter](framework-platform-gaps.md#c16-security-counter)) | Crux change needed |
| 9 | Network | Connection, request or event flood | Denial of service | Network limits (A1); supervision in a higher priority band (specification section 7.4); a size limit and rotation of persisted events | No request rate limit at the pin ([C18](framework-platform-gaps.md#c18-request-rate-limit)). Without `CONFIG_CRUX_NETIF_RECEIVE_LIMIT`, which is off by default, enough received frames can take the processor from every thread, and the [flood log](../../networking-contract.md#flood-log) only reports it. With it, the control goes on and the network may stop; no board has run it ([receive limit](../../networking-contract.md#receive-limit)) | At the pin; Crux change needed |
| 10 | Wall time | Forged SNTP replies, or a forged DNS answer that names another time server | Tampering | Every timing decision uses the monotonic clock | Audit timestamps can be falsified | Specified |
| 11 | Console, debug port | Access in production | Elevation | Console choice (D16) and debug-port lockdown recorded by the product (H2) | Defined by the product | Product |
| 12 | Device | Fault or reset loop | Denial of service | Watchdog, boot counter and safe mode (R1 to R3) | Safe mode cannot escape a fault in its own services | Specified |
| 13 | Image | Memory corruption in the application or framework | Elevation | Stack canaries and hardware stack protection (SEC6) | No memory partition between application and framework | Specified |
| 14 | Security events | Loss or forgery of records, or events that fill the volume | Repudiation, denial of service | Event list (L1); persistence with an opt-out, a size limit and rotation | Records are not tamper-proof, rotation drops the oldest, the RAM ring is lost at a reset unless persisted, and a reader that holds a persisted file open stops persistence until it closes ([C17](framework-platform-gaps.md#c17-security-event-persistence)) | At the pin (Experimental); not adopted by the framework |
| 15 | All | A component with a known vulnerability | All | SBOM and vulnerability matching (V1, V2) | Matching needs identifiers that `west spdx` does not always emit (specification section 6.3) | Specified |
| 16 | Volume | Data left after a factory reset, or a reset cut by a power loss | Disclosure, tampering | Factory reset scope and the recorded erase method (SEC8): the command stops SSH, removes the files below the data root, the file area's `update` directory, the log files' `log` directory and the crash records' `crash` directory, the [directories of older images](../capabilities.md#directories-on-the-volume) and the settings file, then erases the accounts last and keeps the device identity; a cut reset is repeated until the erase completes (specification section 5.3; the storage scenario cuts the power before the erase) | File removal leaves old blocks on the medium unless the product erases them; a factory reset in an older image leaves the files in the directories that it does not know; the kept TLS key is as readable as the rest of the store to a person with the medium and the chip ID, so a change of owner needs device preparation again (Crux `credential_store_zephyr.h`) | Implemented; product |
| 17 | Web, serial | Malformed input | Tampering, denial of service | Crux Web request body and time limits; host fuzzing of the retained-record decode and the framework's management text parsers (Q1); Crux fuzzes its command line and its configuration routes | Zephyr's HTTP parser is not fuzzed by this repository | At the pin; implemented |
| 18 | Serial | An operator stop or start of the application by a session without the right | Elevation | Both commands need an Access login and the permission `system.reboot` (SEC4); the application scenario shows both refused to an account of a role that only reads | Every session that may restart the device may also stop the application; no permission of its own yet | Implemented |
| 19 | Application status items and parameters | An item or parameter exposed with a weak permission | Disclosure, tampering | Crux requires a read permission for every item and parameter, and a write permission for a writable parameter; the product reviews its application's tables | The framework does not judge the permissions that the application names | Product |
| 20 | Volume | Application data fills the volume and leaves no space for the credential store and the settings | Denial of service | A byte limit of the application data root, enforced by Crux File, and storage reported degraded at the limit (specification section 5.4) | Files written outside Crux File are not counted (Crux `docs/file-contract.md`, "Root byte limits") | Implemented |
| 21 | Device | An application that hangs, stalls a thread or fails | Denial of service | A channel per application thread, deadlines on `init`, `start` and `stop`, `safe_state` before a reset, and a reset on a hang (specification sections 3 and 4) | Outputs keep a safe state across a reset only through the board's hardware default, and application threads can overwrite outputs after the supervisor's `safe_state` until the reset (specification section 3.3) | Implemented |
| 22 | Device | A Crux service thread of device management that hangs | Denial of service | A task watchdog channel per started Crux service thread, fed from Crux's progress function, and a reset on an expiry (specification section 4.3, C8) | A hang of SSH or time synchronisation raises an alarm and no reset, so a hung SSH connection keeps its place until a restart; with `CONFIG_CRUX_FRAMEWORK_ALARM_RESET`, off by default, an alarm that lasts resets the device, so one hung SSH connection is then enough to restart it, about once a day; the HTTP server thread and Zephyr's network and logging threads are still supervised indirectly; the file log's thread is not supervised, and `log status` shows when it hangs | Implemented |
| 23 | Log files | A person or a role without the right reads secrets or personal data from the log | Disclosure | `log.read` for the administrator, and for a role of the product only when the product names it; no Crux line holds a password, key or token, which the scenario `log_file` checks for known values; the factory reset removes the files | The files are not encrypted, so the holder of the medium reads them; the product's own lines are its responsibility | Implemented; product |
| 24 | Log files | A flood of messages, or files that fill the volume or wear it out | Denial of service | A byte limit of the directory, a check of the volume size at the start, writes at least 10 s apart, and a thread below the application's | A flood drops messages, which are counted; the wear on a real medium is not measured | Implemented |
| 25 | Log files | The files are changed or removed to hide an action | Repudiation | Nobody writes the area, a removal by command leaves a security event | The holder of the medium can change them without a trace: they are not the audit record | Implemented; product |
| 26 | Crash records | A person or a role without the right reads a password or a key from a stored dump | Disclosure | Off by default; the area `crash` and the commands need `access.manage`, which no role of a product can have; the scenario `crash_files` checks it for a role that only reads; five records by default, 20 at most, and one more while a new one is written; `crash clear` and the factory reset remove the files and overwrite the RAM | The files are not encrypted, so the holder of the medium reads them; a removed file can leave its blocks | Implemented; product |
| 27 | Crash records | A fault that comes back at every start, or a record that makes the store fail, wears the medium or keeps the device restarting | Denial of service | Two records of one place, a byte limit of the directory, and two attempts before the dump is erased | The wear on a real medium is not measured | Implemented |
| 28 | Reset input | A person at the device erases it, or an input that is stuck erases it at every start | Denial of service | Off by default; the input must be held and then released in time, so a stuck input changes nothing; the product decides where the input is; the reset is recorded and reported at the next start | Whoever reaches the input while the device starts can erase it, and needs no login | Implemented; product |
| 29 | Reset input | After the reset, the person makes the first account and takes over the device | Spoofing, elevation | The reset removes the data and the settings before the accounts, so the new account finds none of them; first-account setup needs the serial console (SEC1) | The device identity stays, so clients still trust the device: an operator who did not start the reset must act on its record | Implemented; product |
| 30 | Reset record | The record is damaged or changed, to hide a reset or to keep the volume unmounted | Repudiation, denial of service | Two copies, a CRC-32 and a check at each start; a record that cannot be read keeps the volume unmounted instead of guessing | The CRC finds damage, not forgery; two damaged copies, or a contradicting copy that cannot be written again, stop device management until service (specification section 5.7) | Implemented; product |
| 31 | SSH | Password guessing, or a login with a key that the account does not hold | Spoofing | Every password and key login goes through Crux Access, with the login delay per source and per name of row 1 and its events (SEC5); three attempts and 30 s for each connection by default; user keys are Ed25519 or ECDSA P-256 only | As row 1: a flood from many sources can keep network login delayed up to the cap | Implemented |
| 32 | SSH | Another device answers in place of this one | Spoofing, disclosure | A host key of the device's own, made at the first start, kept in the credential store and through a factory reset; the log shows its fingerprint; without a host key SSH does not start | An operator who skips the fingerprint check at the first connection; no command replaces a host key | Implemented |
| 33 | SSH | Eavesdropping, changed traffic or protocol downgrade | Disclosure, tampering | Strict key exchange, and a list fixed at build time: `curve25519-sha256` and `ecdh-sha2-nistp256`, with `mlkem768x25519-sha256` first in a build with [`CRUX_SSH_WOLF_OFFER_MLKEM`](../../ssh-wolf-provider.md), off by default; AES-GCM, and AES-CTR with HMAC-SHA-256; no CBC, no SHA-1, no RSA ([provider results](../../ssh-validation.md#results)) | A new key exchange during an SFTP transfer, or one that the server starts, is not covered by a test ([provider limits](../../ssh-wolf-provider.md#what-was-not-verified)) | Implemented |
| 34 | SSH | Clients that connect and do not log in take every connection, or the memory of SSH | Denial of service | Four connections and 30 s to log in by default; when all are taken, a connection that has not logged in [makes room for a new client](../../ssh-wolf-provider.md#room-for-a-new-client), and one that has logged in never does; idle and absolute session limits; a heap of its own beside Mbed TLS, sized by [a rule](../../ssh-wolf-provider.md#resource-use) | A bound, not a full defence: clients from enough addresses, or from the user's own address, can still delay a user or keep one out | Implemented |
| 35 | SSH command line, SFTP | A session runs a command, or reaches a file, without the right or outside an area | Elevation, disclosure | The command line checks the permission of each command; a product's commands run over SSH only with `CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH`; the Crux File service checks the session and the permission at each operation, and its one path parser accepts `/area/name` only ([traversal](../../sftp-design.md#traversal)) | The permissions that a product's policy and commands name are the product's | Implemented; product |
| 36 | SSH | A refused action leaves no record | Repudiation | Logins, denied commands and name or permission refusals of files leave security events; a connection that reaches the attempt limit leaves `ssh.auth_limit` | A refusal before the login reaches Access leaves no event ([event contract](../../security-event-contract.md#from-the-ssh-adapter-port)); the [SFTP design](../../sftp-design.md#each-refusal-and-its-event) lists the file refusals without one | Implemented |
| 37 | HTTPS beside SSH in one image (Experimental, ADR-0034) | Two cryptographic libraries in one image: a second TLS stack, a shared resource that runs out, or a key that shows in the timing of AES | Disclosure, denial of service | The build refuses a second TLS stack, a second PSA provider, missing locks of the PSA core, and an SSH AES that is not constant-time; web management and SSH share seven sessions, three for each account; the application template sets the [key slots and the heaps](../../../templates/product/README.md#https-and-ssh-in-one-image) for both | AES in HTTPS and in the credential store is table-based, accepted only while the profile is Experimental ([ADR-0034](../../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md#decision), X4); a product measures its own load | Implemented; product |
| 38 | Remote syslog | Another server receives the log, or the log is read or changed on the way | Spoofing, disclosure, tampering | No clear text; the device checks the server at each connection, by the SHA-256 fingerprint of its certificate or by authority, name and a set clock; RSA keys below 2048 bits are refused, and with authorities SHA-1 signatures too; no session is resumed | Revocation is not checked; the server's operator reads the log, and `crux_syslog_set_security_events(false)` keeps the security event lines back; the product's own lines are its responsibility | At the pin (Experimental); product |
| 39 | Remote syslog | A server that is absent or slow, or a flood of messages, holds the device | Denial of service | A bounded queue and a thread of its own, so that logging never waits for the network; time limits for connect and send; retries 5 s to 5 min apart | Messages that do not fit are dropped and counted; no board evidence exists for the connection | At the pin (Experimental) |
| 40 | Remote syslog | Messages are lost, or another sender writes to the server in the device's name | Repudiation | A sequence number in each message, so that the server sees a gap | It is not an audit log: syslog has no receipt, and the device sends no client certificate, so the server does not authenticate it ([remote syslog](../../logging-contract.md#remote-syslog)) | At the pin (Experimental); product |
| 41 | ARP, DHCP | A device on the local network gives false answers, to take over the address or to redirect traffic | Spoofing, denial of service | HTTPS, SSH and remote syslog identify the other side by key or certificate, not by address; a DHCP lease sets only the address, the netmask and the gateway, and the build refuses time, name and log servers from it | The device can become unreachable: ARP and DHCP have no authentication | Implemented |
| 42 | Second network interface | Management is reached from a network that the product did not choose for it | Elevation | The device drops connections to the ports of HTTPS management and SSH there by default and does not forward between the interfaces | The filter covers these two TCP ports only: a listener of the application answers on both interfaces unless it is bound to one address, and a VLAN on the second interface is not covered. The filter excludes the receive limit of row 9. It covers IPv4 only | Implemented; product |
| 43 | SSH command line, SFTP | Malformed input | Tampering, denial of service | Crux's [wire checks](../../ssh-wolf-provider.md#wire-checks) refuse a user name, user key, command or subsystem request of any other form before a Crux callback; the suites `Ssh.wire` and `Ssh.wire_mutations` and the conformance case `malformed_key_blobs_are_refused` [test them](../../ssh-wolf-provider.md#tests) with truncated, changed and random input | wolfSSH parses each packet before these checks | Implemented |

## 5. Annex I applicability

The point texts are unofficial text of Regulation (EU) 2024/2847, not checked against the Official Journal.
[Specification section 6.5](framework-spec.md#65-cra-annex-i-traceability) maps each point to requirements and criteria.

| Point | Applies | Reason |
|---|---|---|
| Part I (1) risk-based design | Yes | This page is the framework's part of the risk assessment |
| Part I (2)(a) no known exploitable vulnerabilities | Yes | The image contains third-party components |
| Part I (2)(b) secure by default, reset to the original state | Yes | The framework sets the default configuration and the factory reset |
| Part I (2)(c) security updates | In part | Security updates apply; the product decides its update default from its risk assessment and records the default and the reason in its technical documentation (Article 13(4)) |
| Part I (2)(d) protection from unauthorised access | Yes | Device management is reachable from the network |
| Part I (2)(e) confidentiality | Yes | In transit by TLS; at rest by a product record, because the protection depends on the medium and SoC |
| Part I (2)(f) integrity | Yes | Configuration, retained record, credentials and image |
| Part I (2)(g) data minimisation | Yes | The framework stores only the assets of section 2 |
| Part I (2)(h) availability, resilience to denial of service | Yes | Device management is reachable from the network |
| Part I (2)(i) impact on other networks | Yes, small | In the reference configuration, the base image sends SNTP and ARP traffic only |
| Part I (2)(j) limit attack surfaces | Yes | Services, console and debug port are build or product choices |
| Part I (2)(k) reduce the impact of an incident | Yes | Exploitation mitigation of the image |
| Part I (2)(l) record internal activity, with an opt-out | Yes | The framework records security events |
| Part I (2)(m) remove all data and settings | Yes | The framework owns the factory reset |
| Part II (1) to (7) vulnerability handling | Yes | The repository supplies the SBOM, the scan, the disclosure text and the release evidence |
| Part II (8) security updates free of charge | No | An organisational duty of the manufacturer (specification section 6.6) |

## 6. Product extension

A product copies this page's structure and adds:

- its own assets, such as process data and outputs, and its interfaces, such as field networks and its own ports;
- its threats and mitigations, and the residual risks that it accepts;
- its records for SEC9, D16 and the debug port, and its update default under Part I (2)(c);
- the risk sign-off, which is an organisational duty (specification section 6.6).

The product threat model template for this extension is a deliverable of the Product readiness stage (specification section 6.3).
