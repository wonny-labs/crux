# Security policy

This page is for anyone who finds a vulnerability: how to report it, the response times and what the repository promises about support. This page is the temporary home of the framework's security policy, until the Crux security policy file lands (ADR-0032 M7); then this page is removed.

## Reporting a vulnerability

Report a suspected vulnerability in this repository privately. Use one of these channels:

- **GitHub:** on the public repository, use **Report a vulnerability** on the Security tab (GitHub private vulnerability reporting) when the tab shows it.
- **Jira:** where the repository is hosted without GitHub private vulnerability reporting, the private channel is a Jira issue with a restricted security level.

If you have no Jira access and the GitHub tab does not show the option, follow these steps:

1. Tell the repository owner that you have a report. Give no technical detail.
2. The maintainers open a restricted Jira issue for the report.
3. Do not send technical details until the maintainers confirm how to share them.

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

The maintainers handle a report privately and coordinate the disclosure with the reporter. On GitHub they use a private security advisory. In the Jira channel they use the restricted issue. The advisory template applies in both channels.
The maintainers request the CVE.
The maintainers publish the advisory, with its CVE identifier, together with the release that fixes the vulnerability, and no later than day 90.
If no fix exists on day 90, the maintainers publish the advisory on day 90 anyway, with the mitigations that exist.
In the Jira channel, the maintainers publish the advisory with the release notes, where releases are published.
In the Jira channel, if no release is published on day 90, the maintainers publish the advisory on day 90 on its own, where releases are published.
If the maintainers and the reporter agree to extend the 90 days, the agreed date replaces day 90 in this section. Publication then happens on that date, with the mitigations if no fix exists.
This publication is the coordinated disclosure.
The advisory template is [docs/framework/security-advisory-template.md](security-advisory-template.md).

## Scope

This is the framework, the optional layer for products built on [Crux](https://github.com/wonny-labs/crux).
The GitHub Actions workflows build it.
No Jenkins run is recorded.
Of the images that `main` builds, only boot log lines of `base` across resets are recorded from a board
([roadmap](roadmap.md#what-has-run-on-a-board)).
A weakness in Crux itself belongs in the Crux repository.
A report here can be redirected there.

## Support

This repository gives no support period.
Only the latest release, if one exists, is supported.
There is no release yet.
