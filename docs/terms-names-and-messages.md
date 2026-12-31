# Terms, names, comments and messages

This page is for anyone who writes code, comments, log lines, Kconfig options, scripts or tests in Crux or in a product built on Crux.
It sets one way to choose terms and to word identifiers, comments, log and console messages, Kconfig prompts and help, and script and test names.

In short: use the upstream term, write comments that say what and why, write each log event as one short line with `key=value` values and no secrets, and follow Zephyr's Kconfig and Twister rules.
Each rule gives its reason and the source it follows.
Owner: the Crux maintainers.
A change to this page is a pull request to this repository.

## How to read this page

Rules come from these sources, in this order:

1. The official documentation of Zephyr, NXP, west and CMake.
2. Other platforms and common practice: Linux, Python (PEP 8), RFC 5424 (syslog) and the Open Worldwide Application Security Project (OWASP).
   MCUboot, Trusted Firmware-M (TF-M) and IEC and ISO standards rank here too, but no rule on this page cites them, and they were not read for it.
3. A project-specific workaround, only where no source above has one.

Each rule carries one label, with the terms that the [naming registry](naming-registry.md#industry-practice) uses:

| Label | Meaning |
| --- | --- |
| Standard | The cited source states the rule for the code it governs. |
| Documented but optional | Another project's rule, or a recommendation, that Crux adopts. |
| Project-specific workaround | No source read states it. The reason is Crux's own. |

Other pages own related rules, and this page does not repeat them:

| Topic | Home |
| --- | --- |
| Name prefixes, area words and short forms | [Naming registry](naming-registry.md) and [CONTRIBUTING.md](../CONTRIBUTING.md#making-changes) |
| Which output to use: Zephyr `LOG_*`, Crux Logging or `printk` | [Coding guidelines: Logging](coding-guidelines.md#logging) |
| Public API names and Doxygen comments | [Coding guidelines](coding-guidelines.md#public-api-design) |
| Wording of documentation pages | [Documentation guidelines](documentation-guidelines.md) |
| The meaning of each Crux term | [Glossary](glossary.md) and [management glossary](management-glossary.md) |

The rules apply to new and changed text.
Do not change unrelated code only to follow them.
A log line or marker that a test or a product matches is an interface: change it only together with every check that matches it.

## Terms

| Rule | Reason | Source |
| --- | --- | --- |
| Use the term of the owner of the thing: Zephyr's term for a Zephyr facility (log module, work queue, devicetree node, board target), NXP's term for an NXP peripheral (LPUART, FlexSPI), CMake's term for a build concept (target, preset) and west's term for the workspace (manifest, project). | A reader can then look the term up in the owner's documentation. A Crux word for an upstream concept makes the reader translate. | Project-specific workaround, following the order of sources above |
| Use one term for one concept everywhere: in documents, identifiers, comments and messages. Record a Crux term in the [glossary](glossary.md) before using it. | Two words for one thing make the reader look for two things. | Project-specific workaround; the [naming registry](naming-registry.md#rules-for-crux-names) states the same for identifiers |
| Coin a Crux term only when no source above has one, and define it in the glossary. | A coined term needs a definition that every reader can find. | Project-specific workaround |
| Use inclusive terms: `controller` and `target` (or `peripheral`) for a bus, `primary` and `secondary`, `allowlist` and `denylist`. Keep a term that an external specification fixes. | Zephyr bans the offensive terms in new code, comments and documentation, and maps them per bus. | Standard: Zephyr [coding guidelines](https://docs.zephyrproject.org/latest/contribute/coding_guidelines/index.html), rule A.2 |
| Write "thread context", not "task context", in portable contracts. | Crux contracts are not tied to one operating system's word. | Project-specific workaround, in the [coding guidelines](coding-guidelines.md#public-api-design) |

No company, customer or proprietary product name appears anywhere, as [CONTRIBUTING.md](../CONTRIBUTING.md#content-rules) says.

## Identifiers

Prefixes, area words and short forms follow the [naming registry](naming-registry.md#rules-for-crux-names).
This section adds only the rules below.

| Rule | Reason | Source |
| --- | --- | --- |
| Put the unit in the name of a raw value: `timeout_ms`, `size_bytes`, `age_s`. | The unit is then visible at every use. | Project-specific workaround, in the [coding guidelines](coding-guidelines.md#coding-conventions) |
| Use the same word in an identifier, its log key and its document. A value logged as `timeout_ms=` comes from a variable named `timeout_ms`. | A reader can then search one word across code, logs and documents. | Project-specific workaround |
| Keep the names of Zephyr, vendor and third-party identifiers. | Renaming them breaks the link to their documentation and upstream updates. | Project-specific workaround, in [CONTRIBUTING.md](../CONTRIBUTING.md#making-changes) |

## Comments

| Rule | Reason | Source |
| --- | --- | --- |
| State what a function or block does and, where it is not obvious, why. Do not explain how the code works line by line. | The code shows how. A comment adds the purpose and the reason that the code cannot show. | Documented but optional: Linux [coding style](https://docs.kernel.org/process/coding-style.html), "Commenting" |
| Keep a comment short: one or two sentences. Put design reasons and verification in the component's contract and link it. | A long comment goes stale and hides the code. | Project-specific workaround, consistent with the [coding guidelines](coding-guidelines.md#public-api-documentation) |
| Hold no history in a comment: no issue or pull request number, no date, no `was changed` or `previously`. State the current behaviour. | Git history and the pull request hold the history. An issue reference goes stale when the issue closes. | Project-specific workaround, as [section 5 of the documentation guidelines](documentation-guidelines.md#5-current-state-only) states for pages |
| Use `/* */` in C, and `/** */` for Doxygen. Do not use `//` in C. | Zephyr's code style does not allow `//` in C. | Standard: Zephyr [code style](https://docs.zephyrproject.org/latest/contribute/style/code.html) |
| Do not leave code commented out. | Commented-out code is not built, so nothing keeps it correct. | Standard: Zephyr [coding guidelines](https://docs.zephyrproject.org/latest/contribute/coding_guidelines/index.html) |

## Log and console messages

These rules cover Zephyr `LOG_*` calls, Crux Logging (`crux_log_write`) and console lines written with `printk` or `printf`.
Which of them a kind of code uses is in [Coding guidelines: Logging](coding-guidelines.md#logging).

### Modules and tags

| Rule | Reason | Source |
| --- | --- | --- |
| Give each module one log module name. Register it once with `LOG_MODULE_REGISTER`; the module's other files use `LOG_MODULE_DECLARE`. | Each Zephyr log module needs a unique name, and the name prefixes every line. | Standard: Zephyr [logging](https://docs.zephyrproject.org/latest/services/logging/index.html) |
| Give each module that uses Crux Logging one tag: its area word in lower case, such as `time` or `cli`. | The tag says where a line comes from, so the text does not need to. | Project-specific workaround; the [logging contract](logging-contract.md) sets the tag characters |
| When Crux's own code (`framework/`, `components/`, `zephyr/`) gets a new tag, add it to `CRUX_LOG_SOURCES` in `components/logging/ports/zephyr/logging_zephyr.c`. The [logging contract](logging-contract.md) gives the source name it then prints on Zephyr. The new tag breaks the build of a product that [declared the same one](logging-contract.md#product-log-sources). | A Zephyr log source is created at build time, so the port lists Crux's tags. `tests/build/test_logging_sources.py` fails while the list and the tags differ. | Project-specific workaround; each source is a Zephyr [module instance](https://docs.zephyrproject.org/latest/services/logging/index.html#logging-in-a-module-instance) |

### Levels

Use the four levels with the meanings that Zephyr's `log.h` gives them.
Crux Logging's `CRUX_LOG_ERROR`, `CRUX_LOG_WARN`, `CRUX_LOG_INFO` and `CRUX_LOG_DEBUG` map to them one to one.

| Level | Use it for | RFC 5424 severity |
| --- | --- | --- |
| `ERR` | A severe error, such as one from which the module cannot recover: a service that does not start, a write that is lost. | 3, Error |
| `WRN` | An unusual situation that is not necessarily an error: a retry, a fallback, an operator's factory reset. | 4, Warning |
| `INF` | A generic message for the user or operator: a service started, a link came up. | 6, Informational |
| `DBG` | Information for developers. | 7, Debug |

Source: Standard for the levels and their meanings, Zephyr [logging](https://docs.zephyrproject.org/latest/services/logging/index.html) and the comments on `LOG_ERR` to `LOG_DBG` in `include/zephyr/logging/log.h`.
The severity column is documented but optional: [RFC 5424](https://www.rfc-editor.org/rfc/rfc5424) section 6.2.1, for tools that map log lines to syslog.
Report a failure once, at the level of the module that detects it; callers that only pass the status up do not log it again.
This is a project-specific workaround, as [Writing a product driver](writing-a-product-driver.md) says for drivers: a failure logged at each level of a call chain looks like several failures.

### Wording

| Rule | Reason | Source |
| --- | --- | --- |
| Write one short line per event: the subject first, then the outcome, then the values. Example: `phase storage failed err=-5`. | A short line is easy to scan and to match. Many Zephyr error lines use `failed` in the same way. | Documented but optional: Linux [coding style](https://docs.kernel.org/process/coding-style.html), "Printing kernel messages", asks for concise and unambiguous messages |
| Start with a lower-case word, unless the word is a proper name or an acronym. End with no full stop. Do not add `\n` to a `LOG_*` format string. | The log system ends the line itself. One form makes lines easy to compare. | Linux coding style for the full stop (documented but optional); Project-specific workaround for the rest |
| Use the same words for the same event everywhere. When two modules report the same kind of event, use the same outcome word: `started`, `stopped`, `failed`, `refused`, `ready`. | A reader or a tool can then find every occurrence of one event with one search. | Project-specific workaround; OWASP's [Logging Cheat Sheet](https://cheatsheetseries.owasp.org/cheatsheets/Logging_Cheat_Sheet.html) asks for a consistent, documented format |
| Keep each format string on one source line. | `grep` then finds the message in the source. | Documented but optional: Linux coding style, "Breaking long lines and strings" |
| Do not put a product, vendor or framework name in the message text, such as `Crux` or a product name. Give such a name as a value where it matters: `image=<name>`. | The log module name or tag already says where a line comes from. A component runs in many products, so a name in its text is wrong in the next one. | Project-specific workaround |

### Values

| Rule | Reason | Source |
| --- | --- | --- |
| Write each value as `key=value`, with no spaces around `=`. A key is lower case, with `_` between words, at most 32 characters, and holds no space, `=`, `"` or `]`. | One fixed form lets a person and a tool read every value the same way. | Documented but optional: modelled on the parameter names of RFC 5424 section 6.3.3. A Crux line is plain text, not RFC 5424 structured data |
| Put the unit in the key: `timeout_ms=500`, `age_s=30`, `size_bytes=512`. | The unit then travels with the value. | Project-specific workaround, matching the identifier rule |
| Write a negative `errno` as `err=<number>` and a Crux status as `status=<number>`. | Zephyr lines show an error in several forms, such as `(%d)`, `err %d` and `: %d`; Crux picks one per kind of result. | Project-specific workaround |
| Write a hexadecimal value with `0x`: `id=0x4b`. A fixed width for a number, such as `0x%08x`, is allowed. | `0x` shows the base. Zephyr restricts the width of strings only. | Project-specific workaround for `0x` |
| Do not give a `%s` a width or a precision (`%8s`, `%.*s`) in a `LOG_*` call. Cast a `char *` printed with `%p` to `void *`. | Zephyr logging builds a message from the argument types, not the format string, so it does not support these. | Standard: Zephyr [logging](https://docs.zephyrproject.org/latest/services/logging/index.html), "Recommendations and limitations" |
| Never let untrusted input put a carriage return, line feed or other control character into a line. | Such a character forges a second log line. Crux Logging rejects control bytes for this reason. | Documented but optional: OWASP [Logging Cheat Sheet](https://cheatsheetseries.owasp.org/cheatsheets/Logging_Cheat_Sheet.html), event data sanitisation |

### What never goes into a line

Never log a password, an encryption key or other secret, a session identifier, an access token, a database connection string or sensitive personal data.
Source: documented but optional, the "Data to exclude" list of the OWASP [Logging Cheat Sheet](https://cheatsheetseries.owasp.org/cheatsheets/Logging_Cheat_Sheet.html).

Never log a cross-site request forgery (CSRF) token either.
This is a project-specific workaround: OWASP's list does not name it, but the token authorises requests in a session as a session identifier does.
Log a fingerprint, a length or a result instead, such as `certificate sha256=<fingerprint>`.

Never log a device serial number.
This is a project-specific workaround and is stricter than OWASP, which lists a device identifier among the attributes an event may record.
Logs leave the device in support data, and a serial number ties a log to one unit and its owner.

### Start lines and test markers

| Rule | Reason | Source |
| --- | --- | --- |
| The application does not print a banner of its own. Where `CONFIG_BOOT_BANNER` is on, the Zephyr kernel prints `*** Booting Zephyr OS build <version> ***` with `printk`. Where it is off, as in the application template (`templates/product/app/prj.conf`), the application's start line below marks the boot. | One marker per boot keeps a long log easy to split into boots. | Project-specific workaround; Zephyr `kernel/banner.c` and `kernel/Kconfig` only for the fact that the kernel prints the banner |
| The application logs its start once, at `INF`, with its name and version as values: `application started name=<name> version=<version>`. Components return a status and log only when a diagnostic is needed, as [Coding guidelines: Logging](coding-guidelines.md#logging) says. | The start line marks where the application begins, and it is the only boot marker when the kernel banner is off. | Project-specific workaround; OWASP lists application start-up as an event to log (documented but optional) |
| A line that a Twister console harness, a pytest script or a product test matches is an interface. Write it with `printk` as an upper-case marker with values, such as `CRUX_HELLO_READY composition=zephyr`, and change it only with its check. A marker is exempt from the lower-case rule and from the rule against names in the text, because the harness matches it as one fixed token. | Twister matches output lines with the regular expressions of `harness_config`, so a changed word fails the test. | Standard for the harness: Zephyr [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html), console harness; project-specific workaround for the marker form |

## Kconfig prompts and help

| Rule | Reason | Source |
| --- | --- | --- |
| Name the feature in the prompt, not the action: `File provider on LittleFS`, not `Enable LittleFS support`. | A boolean option already means on or off. | Documented but optional: Zephyr [Kconfig tips](https://docs.zephyrproject.org/latest/build/kconfig/tips.html), "Prompt strings" |
| Inside the `if` block or `menuconfig` of an enabling symbol, leave the scope words out of the prompt, such as `Crux` and the component name. | The menu already shows the scope. | Standard: Zephyr [Kconfig style](https://docs.zephyrproject.org/latest/contribute/style/kconfig.html), "Configuration Symbol Organization" |
| Order the words of an enabling symbol from general to specific, and the words of its prompt from specific to general. | A menu can then be filtered by the scope word. | Standard: Zephyr Kconfig style, "Naming Conventions" |
| Mark an experimental option with ` [EXPERIMENTAL]` at the end of its prompt and `select EXPERIMENTAL`. | `CONFIG_WARN_EXPERIMENTAL` then warns the user at build time, and the menu shows the state. | Standard: Zephyr [application development](https://docs.zephyrproject.org/latest/develop/application/index.html), "Experimental features", for the suffix, and the help of the `EXPERIMENTAL` symbol in `Kconfig.zephyr`, which a feature must select |
| Mark a deprecated option with `select DEPRECATED` and ` [DEPRECATED]` at the end of its prompt. | `CONFIG_WARN_DEPRECATED` then warns the user at build time, and the menu shows the state. | Standard for `select DEPRECATED`: the help of the `DEPRECATED` symbol in `Kconfig.zephyr`. Project-specific workaround for the suffix, following common practice in Zephyr's own Kconfig files; no Zephyr page read documents it |
| Write help as full sentences: what the option does, its unit and range, and what its default means. | The help is the only text a user sees in `menuconfig`. | Project-specific workaround |
| Indent with tabs, and help text with one tab and two spaces. Keep lines to 100 columns. | Zephyr's Kconfig style asks for it, and this repository's C formatting does not apply to Kconfig. | Standard: Zephyr Kconfig style, "Basic Formatting Rules" |

## Script and test names

| Rule | Reason | Source |
| --- | --- | --- |
| Name a shell script under `scripts/` as a verb and an object in lower case with hyphens: `check-format.sh`, `test-logging.sh`, `build-target.sh`. The list of verbs is open: reuse a verb that existing scripts use, such as `analyze`, `bootstrap`, `build`, `check`, `coverage`, `freeze`, `prepare`, `select`, `test` or `verify`, before adding a new one. | The verb says what the script does, and one verb per kind of task groups the scripts. | Project-specific workaround, matching the existing scripts |
| Name a Python file that another file imports in lower case with `_`: `check_docs.py`. An executable Python script that nothing imports may use the hyphen form. | Python imports a module by an identifier, which cannot hold a hyphen. | Documented but optional: [PEP 8](https://peps.python.org/pep-0008/), "Package and Module Names" |
| Name a Twister test scenario `crux.<area>.<subarea>`, with dot-separated sections of letters, digits, `_` and `=`, unique in its file. Put the area word first and a variant or environment last: `crux.file.littlefs_blk.pool8`. | Twister requires the form, and the area word groups the scenarios of one component. | Standard: Zephyr [Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html), test scenario, suite and case names |
| Name a test case after the behaviour it checks, not after an issue or a run. | The name then says what failed. | Project-specific workaround, in [CONTRIBUTING.md](../CONTRIBUTING.md#port-and-test-names) |

A Twister test case identifier has at least three sections: for Ztest, the scenario, the suite and the test.
The [naming registry](naming-registry.md#registered-exceptions) lists the scenario that keeps an older form.

## Limits

No check enforces this page.
The author and the reviewer of a change apply it.
Existing code that differs is brought in line by separate changes, one kind of rule at a time, each with the tests that match the changed lines.
