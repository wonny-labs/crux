# Claude Code instructions

@AGENTS.md

`AGENTS.md` holds the rules for every agent in this repository and wins over this file. This file adds Claude-specific routing: which skill, model and subagent fits each kind of work.

## Route the work

Inspect the request, the issue or PR, existing decisions and installed skills, then pick the row that fits. Skills are preferences. A rule or script that the repository already has comes first. Then use the first choice. If it is not in the session's skill list, use the fallback and record that. Use an installed skill by its full `plugin:skill` name. Suggest a user-invoked skill to the user instead of running it. Use one skill per kind of work, because skills with similar descriptions can compete. Run one workflow per task and reuse approved requirements and plans.

| Work | First choice | If missing | Do not use for | Model and effort |
|---|---|---|---|---|
| Unclear requirements or a design decision | `mattpocock-skills:grilling`. Suggest `mattpocock-skills:grill-me` to the user. | `superpowers:brainstorming`, with the design in the issue instead of its spec file. Else none: one round of questions, each with a recommendation. | Decisions already recorded or approved | Opus high for cross-component design, otherwise Opus medium |
| Breaking large work into issues | Suggest `mattpocock-skills:to-tickets` to the user | none: propose the issues in the parent issue | Work that is not approved | Sonnet medium |
| Approved multi-step implementation | `superpowers:writing-plans`, then `superpowers:executing-plans` or `superpowers:subagent-driven-development` | none: a short plan in the issue, then the next row | A change small enough for one commit | Opus medium, Opus high on a trigger under "Models and subagents" |
| New behaviour, bug fixes, scripts and tests | `superpowers:test-driven-development` | none: red-green-refactor as `AGENTS.md` requires | A second TDD skill in the same task | Opus medium, Opus high on a trigger under "Models and subagents" |
| Clean-up inside the task | built-in `/simplify`, in the refactor step with the tests passing, for behaviour-preserving changes only. Run the checks again afterwards. | none: refactor by hand in the refactor step | Code outside the task's scope, or a protected path without approval | Same as the work |
| Failing checks or unexpected behaviour | `superpowers:systematic-debugging` | none: reproduce, find the root cause, then fix it with a failing test first | Built-in `/debug`: it reads Claude Code's own session debug log, not code | Opus medium, Opus high if the cause stays unclear |
| Agent guidance and skills | `mattpocock-skills:writing-for-agents` | none: follow `AGENTS.md` and this file | `mattpocock-skills:setup-matt-pocock-skills`: it writes `CLAUDE.md`, `AGENTS.md` and `docs/agents/` | Sonnet medium, Opus medium for an existing protected file |
| External research | `mattpocock-skills:research` | none: web search and fetch, reading each cited source | Sending repository code or private context outside without approval | Sonnet medium |
| Diagrams in repository documents | none: Mermaid in the Markdown file, as existing documents do | — | Generated HTML diagram files in the repository | Sonnet medium |
| Finding files or code | built-in `Explore` agent | `Grep` and `Glob` | Review or audit: use the `reviewer` agent | Haiku medium |
| Author's self-check before review (optional) | built-in `/code-review` without flags. Built-in `/security-review` for a security-sensitive change. | none | Replacing the `reviewer` agent | Same as the work |
| Material review | `reviewer` agent | none: the review waits | Any other review in its place | Opus, fixed in the agent |
| Before claiming completion | `superpowers:verification-before-completion` | none: run the `AGENTS.md` checks and report their output | Built-in `/verify` or `/run` in place of the checks. Use them in addition, and only where a Host or `native_sim` target can run the change. | Same as the work |
| Handoff to another session or agent | Suggest `mattpocock-skills:handoff` to the user | none: record the state as "Completion and handoff" below says | Session-memory plugins | Same as the work |
| Small or mechanical change | none | — | — | Sonnet medium |

For the work in this table, do not use a skill that it does not name. A skill that a named skill calls, such as `superpowers:using-git-worktrees`, `superpowers:requesting-code-review` or `superpowers:finishing-a-development-branch`, runs under the same limits. In `superpowers:finishing-a-development-branch`, never choose the local merge or the discard option: open a Draft PR or keep the branch. Do not install, enable or update a plugin without the owner's approval. Before a new skill or plugin enters this table, record in an issue or PR its source, licence, hooks, side effects, overlap with this table and fit for C and Zephyr. A plugin is enabled as a whole, and its hooks can change every session and subagent.

Skills and subagents add no approval or permissions. When a skill asks for confirmation, continue only if the task's approval and tool permissions already cover the action. A skill's default build and test commands, folders, commits, branches, PRs, installs and clean-up give way to `AGENTS.md` and the task's approval. Use the repository's scripts and presets for builds and tests. A skill sends repository code or private context to an outside service or model only when the task's approval covers it. Record skill outputs such as designs, plans and research in the issue or in existing docs.

In new text for `CLAUDE.md`, `AGENTS.md`, agents and skills, write only what an agent cannot find by reading the repository or would otherwise rediscover every session. Word it plainly, without IMPORTANT, capitals or piled-up emphasis. Keep every existing rule unless an approved change removes it. If a rule is still missed, propose a shorter file or a check, hook or deny rule that enforces it.

### Built-in Claude Code skills with side effects

- Do not use `/code-review ultra`. It uploads the branch to a cloud review.
- `/ship`, `/steward`, `/batch`, `/init` and `/fewer-permission-prompts` need the task's approval. They commit, push or open pull requests, or write `CLAUDE.md` or `.claude/settings.json`.
- `/code-review --comment` needs the task's approval, because it posts the findings to a pull request.
- Use `/code-review --fix` only within the task's scope, because it applies the findings to the working tree.

## Models and subagents

- The models and efforts above are defaults. The main session keeps its selected model. When work needs a different model or effort, delegate it to a subagent and pass both explicitly, or ask the user to switch.
- Code defaults to Opus medium (the `implementer` agent, where installed), also code with threads, buffers or protected files. Use Opus high (the `specialist` agent, where installed) only to change locking, thread or interrupt interaction, memory ownership or layout, a public API, a stored format, or security, boot or update logic; when the cause is still unknown after trying to reproduce it; for cross-component design; or after a second rework at medium failed. State the trigger in the brief. Run Haiku at medium, never low, and do not use max or xhigh. Choose by the reach of the change, not by its size in lines.
- Choose for end-to-end efficiency: the required quality first, then time, retries and rework, then cost. Start with moderate reasoning effort and raise it only on a trigger above. Investigate a failure before reaching for a stronger model.
- A subagent that a skill dispatches uses at least the default model for that work.
- Change a default only through a reviewed change to this file, based on recorded outcomes such as rework.
- Use a subagent for independent review, context isolation, safe parallel work or a different model. Keep work that shares files in one agent.
- A subagent costs extra tokens and may first have to gather context again. On the same task with the same or a smaller model, it gives parallel work or a fresh view, not a better answer. Ask it for a short report.
- Record the exact model ID and effort that ran, or "unknown", and the tool version.

## Review with the reviewer agent

The `reviewer` agent in `.claude/agents/` has read-only tools and a fixed Opus model. Use it for every material review and keep its model. One reviewer reads the whole change once, when the PR, or else the task, is complete: not each commit or draft, and not split by topic. The re-check after blocking findings and the new `PASS` after a later commit, as `AGENTS.md` requires, still apply. A cross-review, which is a second and separate review, is only for a change to security, cryptography, login, boot or update; concurrency, interrupts or memory; a public API, the architecture or a stored data format; a change that is hard to undo on a device; or when the author and the reviewer disagree or a defect survives two fixes. Reviews inside a skill, such as the task reviews of `superpowers:subagent-driven-development`, `superpowers:requesting-code-review` or built-in `/code-review`, do not replace it. It has no shell, so supply the base and head SHAs, the diff command, the diff as a file, the changed protected paths, the acceptance criteria, and the check results with who ran them. Run the checks yourself and record them apart from the review.

## Completion and handoff

Record the revision, the checks as `AGENTS.md` requires, open findings, approvals still needed, and significant skill, delegation and model choices.
