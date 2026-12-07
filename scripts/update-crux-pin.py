#!/usr/bin/env python3
"""Move the Crux pin in a product's west manifest to a commit SHA.

Run it in a product repository. It resolves the target revision (by default the
Crux remote's main branch) to a full commit SHA, rewrites only the revision value
of the Crux project in the manifest, runs the product's optional hook and writes
a summary that can serve as a commit message and pull request text.

A copy of Crux's starter image (templates/product) records the Crux commit it was
made from as `template-revision` under `self: userdata`, set to `none` in the
template. The first pin writes the new SHA there too; later pins keep it. A full
SHA given with --to needs no remote, so a copy can be pinned to a local clone
with `--to "$(git -C crux rev-parse HEAD)"`.

Exit status: 0 the pin moved (or would move, with --dry-run), 3 the pin is
already current, 1 an error, 2 a usage error.
"""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.parse

try:
    import yaml
except ImportError:  # pragma: no cover - west installs PyYAML
    sys.exit("update-crux-pin: PyYAML is required (west installs it)")

EXIT_CHANGED = 0
EXIT_ERROR = 1
EXIT_CURRENT = 3
CRUX_NAME = "crux"
# The name before the rename. Product manifests that still use it keep working, with a note.
OLD_CRUX_NAME = "crux-pilot"
CRUX_NAMES = (CRUX_NAME, OLD_CRUX_NAME)
HOOK = Path("scripts/crux-pin-hook")
# The record of the starter image commit that a copy was made from, under self: userdata.
TEMPLATE_RECORD = "template-revision"
DEPRECATED_NAME = ("the project name crux-pilot is deprecated; name the project crux in the manifest. "
                   "See docs/product-composition.md#old-name-crux-pilot")
TEMPLATE_UNSET = "none"
SHA = re.compile(r"^(?:[0-9a-f]{40}|[0-9a-f]{64})$")


class PinError(Exception):
    pass


# Variables that hold the pin bot's secrets; set from --token-env and --user-env in main().
SECRET_ENV = {"CRUX_PIN_TOKEN"}


def clean_env(extra=None):
    """The environment without the secrets, for Git and the product hook."""
    env = {k: v for k, v in os.environ.items() if k not in SECRET_ENV}
    env.update(extra or {})
    return env


# Git reads no system or user configuration, and ssh no user configuration: a build that ran as the same
# user may have written them, and ~/.ssh/config can run a program.
ISOLATION = {"GIT_CONFIG_NOSYSTEM": "1", "GIT_CONFIG_GLOBAL": "/dev/null", "GIT_ATTR_NOSYSTEM": "1",
             "GIT_SSH_COMMAND": "ssh -F /dev/null", "GIT_NO_REPLACE_OBJECTS": "1"}


def run_git(*args, cwd=None, text=False):
    # Repository hooks never run, Git reads no user or system configuration, and it never sees the secrets.
    return subprocess.run(["git", "-c", "core.hooksPath=/dev/null", *args], cwd=cwd, text=text,
                          capture_output=True, env=clean_env(ISOLATION))


def git(*args, cwd=None):
    result = run_git(*args, cwd=cwd, text=True)
    if result.returncode != 0:
        raise PinError(f"git {args[0]} failed: {scrub(result.stderr.strip())}")
    return result.stdout


def scrub(text):
    """Drop user names and tokens from every URL in a message."""
    return re.sub(r"(://)[^/@\s]+@", r"\1", text)


def redact(url):
    """Drop any user name or token from a URL before it is printed."""
    parts = urllib.parse.urlsplit(url)
    if parts.username or parts.password:
        host = parts.hostname or ""
        if parts.port:
            host += f":{parts.port}"
        return urllib.parse.urlunsplit(parts._replace(netloc=host))
    return url


def find_project(manifest, name):
    projects = (manifest.get("manifest") or {}).get("projects") or []
    if name:
        matches = [p for p in projects if p.get("name") == name]
        if not matches:
            raise PinError(f"no project named {name} in the manifest")
        return matches[0]
    matches = [p for p in projects if p.get("name") in CRUX_NAMES]
    if len(matches) != 1:
        raise PinError("cannot tell which project is Crux; name it with --project")
    if matches[0].get("name") == OLD_CRUX_NAME:
        print("update-crux-pin: note: " + DEPRECATED_NAME, file=sys.stderr)
    return matches[0]


def project_url(manifest, project):
    if project.get("url"):
        return project["url"]
    body = manifest["manifest"]
    remote_name = project.get("remote") or (body.get("defaults") or {}).get("remote")
    remotes = {r.get("name"): r for r in body.get("remotes") or []}
    if remote_name not in remotes:
        raise PinError(f"project {project['name']} has no url and no known remote; pass --remote-url")
    base = str(remotes[remote_name]["url-base"]).rstrip("/")
    return f"{base}/{project.get('repo-path') or project['name']}"


def resolve(url, to, branch):
    """Return (SHA, ref) for --to, or for the branch on the remote."""
    if to and SHA.match(to.lower()):
        return to.lower(), to.lower()
    wanted = [f"refs/heads/{branch}"] if not to else [f"refs/heads/{to}", f"refs/tags/{to}"]
    refs = {}
    for line in git("ls-remote", "--", url, *wanted).splitlines():
        sha, ref = line.split("\t", 1)
        refs[ref] = sha
    found = {}
    for ref in wanted:
        if ref + "^{}" in refs:  # The commit an annotated tag points to.
            found[ref] = refs[ref + "^{}"]
        elif ref in refs:
            found[ref] = refs[ref]
    if not found:
        raise PinError(f"{to or branch} is not a branch or tag of {redact(url)}, and not a full SHA")
    if len(found) > 1:
        raise PinError(f"{to} names both a branch and a tag; pass the full ref's SHA")
    ref, sha = next(iter(found.items()))
    sha = sha.lower()
    if not SHA.match(sha):
        raise PinError(f"the remote returned {sha}, which is not a full SHA")
    return sha, ref


def revision_node(text, name):
    """Return the scalar node of the named project's revision, with its position."""
    root = yaml.compose(text)
    body = mapping_get(root, "manifest")
    projects = mapping_get(body, "projects")
    for item in getattr(projects, "value", []):
        node_name = mapping_get(item, "name")
        if node_name is not None and node_name.value == name:
            node = mapping_get(item, "revision")
            if node is None:
                raise PinError(f"project {name} has no revision line; add one first")
            if not isinstance(node, yaml.ScalarNode):
                raise PinError(f"the revision of project {name} is not a plain value")
            return node
    raise PinError(f"no project named {name} in the manifest")


def mapping_get(node, key):
    if not isinstance(node, yaml.MappingNode):
        return None
    for k, v in node.value:
        if k.value == key:
            return v
    return None


def template_record_node(text):
    """Return the scalar node of self: userdata: template-revision while it is unset, or None."""
    userdata = mapping_get(mapping_get(mapping_get(yaml.compose(text), "manifest"), "self"), "userdata")
    node = mapping_get(userdata, TEMPLATE_RECORD)
    if isinstance(node, yaml.ScalarNode) and node.value == TEMPLATE_UNSET:
        return node
    return None


def replace_scalar(lines, node, new, what):
    """Replace one single-line scalar value in place and drop that line's comment."""
    start, end = node.start_mark, node.end_mark
    if start.line != end.line:
        raise PinError(f"{what} spans several lines")
    line = lines[start.line]
    ending = line[len(line.rstrip("\r\n")):]
    rest = line[end.column:].rstrip("\r\n")
    if rest.strip() and not rest.lstrip().startswith("#"):
        raise PinError(f"unexpected text after {what}")
    # A comment on that line described the old value, so it goes with it.
    lines[start.line] = line[:start.column] + new + ending


def rewrite(text, name, new):
    """Replace only the revision value of one project, and an unset template record."""
    lines = text.splitlines(keepends=True)
    replace_scalar(lines, revision_node(text, name), new, f"the revision of project {name}")
    record = template_record_node(text)
    if record is not None:
        replace_scalar(lines, record, new, TEMPLATE_RECORD)
    result = "".join(lines)
    check(text, result, name, new, record is not None)
    return result


def check(before, after, name, new, first_pin=False):
    """Fail unless the only parsed differences are the new revision and, on a first pin, the record."""
    old_doc, new_doc = yaml.safe_load(before), yaml.safe_load(after)
    for doc, value in ((old_doc, None), (new_doc, new)):
        project = find_project(doc, name)
        if value is not None and str(project.get("revision")) != value:
            raise PinError("the rewritten manifest does not hold the new revision")
        project["revision"] = new
    if first_pin:
        recorded = new_doc["manifest"]["self"]["userdata"]
        if str(recorded.get(TEMPLATE_RECORD)) != new:
            raise PinError(f"the rewritten manifest does not hold the new {TEMPLATE_RECORD}")
        old_doc["manifest"]["self"]["userdata"][TEMPLATE_RECORD] = new
    if old_doc != new_doc:
        raise PinError("the rewrite changed more than the revision; nothing was written")


def workspace_checkout(manifest_path, project):
    """The Crux checkout in the west workspace, if there is one."""
    for parent in manifest_path.resolve().parents:
        if (parent / ".west").is_dir():
            checkout = parent / str(project.get("path") or project["name"])
            return checkout if (checkout / ".git").exists() else None
    return None


def has_commit(repo, sha):
    return run_git("cat-file", "-e", f"{sha}^{{commit}}", cwd=repo).returncode == 0


def commit_log(checkout, url, ref, old, new, limit):
    """Return (lines, note) for old..new, fetching into a temporary clone if needed."""
    temp = None
    try:
        repo = checkout
        if repo is not None and not has_commit(repo, new):
            # A fetch only adds objects and FETCH_HEAD; west's refs stay as they are.
            run_git("fetch", "-q", url, ref, cwd=repo)
        if repo is None or not has_commit(repo, new):
            temp = tempfile.mkdtemp(prefix="crux-pin-")
            repo = Path(temp) / "crux.git"
            git("clone", "-q", "--bare", "--filter=blob:none", "--", url, str(repo))
            if not has_commit(repo, new):
                return [], "The new revision was not found on the remote, so no log is shown."
        if not SHA.match(old.lower()) or not has_commit(repo, old):
            return [], f"The previous revision `{old}` is not a commit SHA here, so no log is shown."
        note = None
        if run_git("merge-base", "--is-ancestor", old, new, cwd=repo).returncode != 0:
            note = "**The new revision does not contain the previous one.** Check that this move is intended."
        out = git("log", "--format=%h %s", "--abbrev=12", f"{old}..{new}", cwd=repo).splitlines()
        if len(out) > limit:
            out = out[:limit] + [f"... and {len(out) - limit} more"]
        return out, note
    except PinError as error:
        return [], f"No log: {error}"
    finally:
        if temp:
            shutil.rmtree(temp, ignore_errors=True)


def summary(name, manifest_rel, old, new, source, lines, note):
    text = [f"build(deps): move the Crux pin to {new[:12]}", "",
            f"Moves `{name}` in `{manifest_rel}` from `{old}` to `{new}` ({source}).", ""]
    if note:
        text += [note, ""]
    if lines:
        text += [f"Commits in Crux since the previous pin ({len(lines)}):", ""]
        text += [f"- {line}" for line in lines]
        text.append("")
    return "\n".join(text)


def product_root(manifest_path):
    result = run_git("rev-parse", "--show-toplevel", cwd=manifest_path.parent, text=True)
    return Path(result.stdout.strip()) if result.returncode == 0 else manifest_path.parent


def run_hook(root, env):
    hook = root / HOOK
    if not hook.exists():
        return
    if not os.access(hook, os.X_OK):
        raise PinError(f"{HOOK} exists but is not executable")
    result = subprocess.run([str(hook)], cwd=root, env=clean_env(env))  # No secrets.
    if result.returncode != 0:
        raise PinError(f"{HOOK} failed with status {result.returncode}; the manifest is already updated")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--manifest", default="west.yml", type=Path,
                        help="the product's west manifest (default: west.yml)")
    parser.add_argument("--project", help="the Crux project's name (default: crux, or the deprecated crux-pilot)")
    parser.add_argument("--to", metavar="REV",
                        help="a full SHA, branch or tag of the Crux remote (default: the head of --branch)")
    parser.add_argument("--branch", default="main", help="the Crux branch to follow (default: main)")
    parser.add_argument("--remote-url", help="fetch from this URL instead of the manifest's, such as a mirror")
    parser.add_argument("--checkout", type=Path,
                        help="the Crux checkout passed to the hook (default: found in the west workspace)")
    parser.add_argument("--summary", type=Path, metavar="FILE",
                        help="write a commit message: a title line, a blank line and the old..new log")
    parser.add_argument("--log-limit", type=int, default=100, help="the most commits to list (default: 100)")
    parser.add_argument("--no-hook", action="store_true", help=f"do not run {HOOK}")
    parser.add_argument("--dry-run", action="store_true",
                        help="leave the manifest alone and run no hook; --summary is still written")
    parser.add_argument("--token-env", default="CRUX_PIN_TOKEN", metavar="NAME",
                        help="a variable kept from Git and the hook (default: CRUX_PIN_TOKEN)")
    parser.add_argument("--user-env", metavar="NAME", help="another variable kept from Git and the hook")
    args = parser.parse_args(argv)
    SECRET_ENV.update(name for name in (args.token_env, args.user_env) if name)

    try:
        with args.manifest.open(newline="") as handle:  # Keeps CRLF line endings.
            text = handle.read()
        manifest = yaml.safe_load(text)
        project = find_project(manifest, args.project)
        name = project["name"]
        url = args.remote_url or project_url(manifest, project)
        old = str(project.get("revision", ""))
        new, ref = resolve(url, args.to, args.branch)
        if old.lower() == new:
            print(f"{name} is already pinned to {new}")
            return EXIT_CURRENT
        updated = rewrite(text, name, new)
        print(f"{name}: {old} -> {new}")
        checkout = args.checkout or workspace_checkout(args.manifest, project)
        if args.summary:
            lines, note = commit_log(checkout, url, ref, old, new, args.log_limit)
            source = f"`{ref}` of {redact(url)}"
            args.summary.write_text(summary(name, args.manifest.name, old, new, source, lines, note))
        if args.dry_run:
            return EXIT_CHANGED
        with args.manifest.open("w", newline="") as handle:
            handle.write(updated)
        if not args.no_hook:
            run_hook(product_root(args.manifest), {
                "CRUX_PIN_OLD": old, "CRUX_PIN_NEW": new, "CRUX_PIN_PROJECT": name,
                "CRUX_PIN_MANIFEST": str(args.manifest.resolve()),
                "CRUX_PIN_CHECKOUT": str(checkout) if checkout else ""})
        return EXIT_CHANGED
    except (PinError, OSError, yaml.YAMLError) as error:
        print(f"update-crux-pin: {error}", file=sys.stderr)
        return EXIT_ERROR


if __name__ == "__main__":
    sys.exit(main())
