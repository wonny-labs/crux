# Security policy

## Reporting a vulnerability

Report a suspected vulnerability in this repository privately.
Use **Report a vulnerability** on the repository's Security tab (GitHub private vulnerability reporting) when the tab shows it.
Where it is not shown, open an issue that asks for a private channel and carries no technical detail, and the repository owner will answer there.

Please do not post exploit details, keys or credentials in a public issue or pull request.

A good report names the commit or release, the build configuration it concerns (`base` or `minimal`) and how to reproduce it.

## Response times

| Step | Target |
| --- | --- |
| Acknowledge a report | 5 working days |
| Assess the report | 10 working days |
| Fix or mitigate the vulnerability | 90 calendar days |

The 90 days count from the day the maintainers receive the report.
The maintainers extend the 90 days only by agreement with the reporter.

## Coordinated disclosure

The maintainers handle a report privately and coordinate the disclosure with the reporter through a private security advisory.
The maintainers request the CVE.
The maintainers publish the advisory, with its CVE identifier, together with the release that fixes the vulnerability, and no later than day 90.
This publication is the coordinated disclosure.
The advisory template is [docs/security-advisory-template.md](docs/security-advisory-template.md).

## Scope

This is a controller framework for products built on [Crux](https://github.com/wonny-labs/crux).
It is built in CI.
No image built from `main` has run on a board.
A weakness in Crux itself belongs in the Crux repository.
A report here can be redirected there.

## Support

This repository gives no support period.
Only the latest release, if one exists, is supported.
There is no release yet.
