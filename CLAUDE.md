# Claude Code instructions

@AGENTS.md

`AGENTS.md` holds the rules for every agent in this repository and wins over this file. This file adds Claude-specific routing: which skill, model and subagent fits each kind of work.

## Route the work

Inspect the request, the issue or PR, existing decisions and installed skills, then pick the row that fits. Skills are preferences. Use an installed skill by its full `plugin:skill` name. Suggest a user-invoked skill to the user instead of running it. Run one workflow per task and reuse approved requirements and plans.

| Work | Skill or agent | Model and effort |
|---|---|---|
| Unclear requirements or a design decision | `mattpocock-skills:grilling` or `superpowers:brainstorming`, one of them. Suggest `mattpocock-skills:grill-me` to the user. | Opus high for design decisions, otherwise Opus medium |
| Breaking large work into issues | Suggest `mattpocock-skills:to-tickets` to the user | Sonnet medium |
| Approved multi-step implementation | `superpowers:writing-plans`, then `superpowers:executing-plans` or `superpowers:subagent-driven-development` | Opus medium, Opus high for complex implementation |
| New behaviour, bug fixes, scripts and tests | `superpowers:test-driven-development` | Opus medium, Opus high where the change touches concurrency, interrupts, memory, a public API or a protected path |
| Failing checks or unexpected behaviour | `superpowers:systematic-debugging` | Opus medium, Opus high if the cause stays unclear |
| Agent guidance and skills | `mattpocock-skills:writing-for-agents` | Sonnet medium, Opus high where the change touches a protected path |
| External research | `mattpocock-skills:research` | Sonnet medium |
| Finding files or code | built-in `Explore` agent | Haiku medium |
| Material review | `reviewer` agent | Opus, fixed in the agent |
| Before claiming completion | `superpowers:verification-before-completion` | Same as the work |
| Handoff to another session or agent | Suggest `mattpocock-skills:handoff` to the user | Same as the work |
| Small or mechanical change | none | Sonnet medium |

Skills and subagents add no approval or permissions. When a skill asks for confirmation, continue only if the task's approval and tool permissions already cover the action. A skill's default build and test commands, folders, commits, branches, PRs, installs and clean-up give way to `AGENTS.md` and the task's approval. Use the repository's scripts and presets for builds and tests. A skill sends repository code or private context to an outside service or model only when the task's approval covers it. Record skill outputs such as designs, plans and research in the issue or in existing docs.

### Built-in Claude Code skills

- `/code-review` without flags may run as the author's optional self-check before the `reviewer` agent.
- Use `/verify` or `/run` only where a Host or `native_sim` target can run the change. They add to the `AGENTS.md` checks and do not replace them.
- Do not use `/code-review ultra`. It uploads the branch to a cloud review.
- `/ship`, `/steward`, `/batch`, `/init` and `/fewer-permission-prompts` need the task's approval. They commit, push or open pull requests, or write `CLAUDE.md` or `.claude/settings.json`.
- `/code-review --comment` needs the task's approval, because it posts the findings to a pull request.
- `/code-review --fix` beyond the task's scope needs the task's approval, because it applies the findings to the working tree.
- Built-in `/debug` reads Claude Code's own session debug log. It does not debug code: use the debugging row above.

## Models and subagents

- The models and efforts above are defaults. The main session keeps its selected model. When work needs a different model or effort, delegate it to a subagent and pass both explicitly, or ask the user to switch.
- Trial from 2026-11-20 to 2026-12-04: general implementation, tests and debugging default to Opus medium instead of Sonnet. Independent of the trial, run Haiku at medium, never low, and do not use max or xhigh. In every row except the fixed reviewer, raise a task to Opus high when it touches concurrency, interrupts, memory, a public API or a protected path, when the implementation is complex, or after a second rework at medium. Choose by the reach of the change, not by its size in lines. During the trial, record reviewer verdicts, reworks, CI failures, human interventions and usage. At its end, keep or revert the default only through a reviewed change to this file based on those outcomes. Until then, the routing table applies.
- Choose for end-to-end efficiency: the required quality first, then time, retries and rework, then cost. Start with moderate reasoning effort and raise it for complex or risky work. Investigate a failure before reaching for a stronger model.
- A subagent that a skill dispatches uses at least the default model for that work.
- Change a default only through a reviewed change to this file, based on recorded outcomes such as rework.
- Use a subagent for independent review, context isolation, safe parallel work or a different model. Keep work that shares files in one agent.
- Record the exact model ID and effort that ran, or "unknown", and the tool version.

## Review with the reviewer agent

The `reviewer` agent in `.claude/agents/` has read-only tools and a fixed Opus model. Use it for every material review and keep its model. Reviews inside a skill, such as the task reviews of `superpowers:subagent-driven-development` or built-in `/code-review`, do not replace it. It has no shell, so supply the base and head SHAs, the diff command, the diff as a file, the changed protected paths, the acceptance criteria, and the check results with who ran them. Run the checks yourself and record them apart from the review.

## Completion and handoff

Record the revision, the checks as `AGENTS.md` requires, open findings, approvals still needed, and significant skill, delegation and model choices.
