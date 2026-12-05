# Security policy

> **Draft placeholder: do not merge.** The team mailbox and the security
> contact are not named yet, and GitHub private vulnerability reporting is not
> enabled. Replace `<team mailbox: not yet named>` and remove this note before
> this file is published.

This page tells security researchers how to report a vulnerability in Crux
privately, and what happens next.

## Supported versions

Crux has no released version yet. Zephyr 4.5 on `main` is a development
baseline with no support promise. Security fixes go to `main` until the first
tag. After the first tag, security fixes go to `main` and to the supported lines
listed here.

Before the first supported line, the targets below apply on `main`, as targets
only. A fix target is then met when the fix is merged on `main`. This is not a
support promise.

## How to report a vulnerability

- Do not open a public issue, pull request or discussion.
- Use GitHub private vulnerability reporting ("Report a vulnerability" on the
  repository's security advisories page), or write to
  `<team mailbox: not yet named>`.
- Include the affected Crux revision (commit SHA or version), the component,
  the board or `native_sim`, the steps to reproduce, the impact you see, and
  whether you know of active exploitation.
- You may report in English and stay anonymous. Tell us if you want credit.

## What happens next

The times below are targets, not guarantees. The 90-day embargo is a maximum,
except where step 7 applies a longer upstream process.

1. We acknowledge your report within 1 week. If you report exploitation, we
   triage it on the same day.
2. We assess the report within 2 weeks and tell you whether we accept it as a
   vulnerability.
3. We agree a disclosure date with you, at most 90 days after your report.
4. We fix the flaw on `main` and on every supported line. We publish the
   advisory when the fixed release is available (before the first supported
   line, when the fix is merged on `main`), and credit you unless you decline.
   If a fix for a Medium or Low severity flaw would miss the 90-day maximum, we
   make a patch (`z`) release with the fix on each supported line before day 90.
5. If the flaw is actively exploited, we aim to publish an advisory with a
   workaround within 7 days of a report that claims exploitation. If we learn of
   exploitation later, the 7-day advisory and 14-day fix clocks start when we
   learn it. We publish the 7-day advisory only if triage accepts the claim
   within that time; if we reject the claim, we tell you and publish no
   advisory. The advisory may come before the fix.
6. If the fixed release is not available when the embargo ends, we publish the
   advisory then, with any workaround.
7. If the flaw is in a third-party component, for example Zephyr, MCUboot or
   Mbed TLS, we report it to that project and follow its process. If its embargo
   is longer than ours (90 days, or 7 days for an actively exploited flaw), its
   process applies and we tell you.

Our security contact role, or its deputy, handles reports and approves
advisories. We request CVE identifiers through GitHub.

## Scope

In scope: code, build files and scripts in this repository.

Out of scope:

- Products built on Crux: report to the product's manufacturer.
- Zephyr and other upstream projects: report to that project.
- Physical attacks that need debug access on an open (development)
  configuration.

## Information for product teams

Crux advisories name the affected Crux versions and commit SHAs, so that a
product can match them against its software bill of materials (SBOM). Product
manufacturers keep their own contact point, support period and incident
reporting.
