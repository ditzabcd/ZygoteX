#!/usr/bin/env python3
import argparse
import datetime
import os
import re
import subprocess
import sys
from pathlib import Path


def run_git(args):
    res = subprocess.run(
        ["git"] + args,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=False,
    )
    return res.returncode, res.stdout.strip(), res.stderr.strip()


def get_latest_tag():
    code, out, _ = run_git(["tag", "--list", "v*.*.*", "--sort=-v:refname"])
    if code == 0 and out:
        for line in out.splitlines():
            m = re.match(r"^v(\d+)\.(\d+)\.(\d+)$", line.strip())
            if m:
                return line.strip(), (int(m.group(1)), int(m.group(2)), int(m.group(3)))
    return None, (0, 0, 0)


def tag_exists(tag_name):
    code, out, _ = run_git(["tag", "--list", tag_name])
    return code == 0 and out.strip() == tag_name


def get_commits_since(last_tag):
    rev_range = f"{last_tag}..HEAD" if last_tag else "HEAD"
    code, out, _ = run_git(["log", rev_range, "--no-merges", "--pretty=format:%H%x1f%s%x1f%b%x1e"])
    if code != 0 or not out:
        return []

    commits = []
    for raw in out.split("\x1e"):
        raw = raw.strip()
        if not raw:
            continue
        parts = raw.split("\x1f")
        sha = parts[0].strip()
        subject = parts[1].strip() if len(parts) > 1 else ""
        body = parts[2].strip() if len(parts) > 2 else ""
        if "[skip ci]" in subject.lower():
            continue
        commits.append((sha, subject, body))
    return commits


def classify_commits(commits):
    sections = {
        "Added": [],
        "Changed": [],
        "Fixed": [],
        "Removed": [],
        "Performance Improvements": [],
        "Internal Changes": [],
    }

    bump_level = "patch"
    conv_re = re.compile(r"^([a-zA-Z]+)(?:\(([^)]+)\))?(!)?:\s*(.+)$")

    for sha, subject, body in commits:
        short_sha = sha[:7]
        has_breaking = "BREAKING CHANGE:" in body or "BREAKING-CHANGE:" in body
        m = conv_re.match(subject)

        if m:
            ctype = m.group(1).lower()
            scope = m.group(2)
            bang = m.group(3)
            desc = m.group(4).strip()

            if bang == "!" or has_breaking:
                bump_level = "major"
            elif ctype == "feat" and bump_level != "major":
                bump_level = "minor"

            prefix = f"**{scope}**: " if scope else ""
            entry = f"- {prefix}{desc} (`{short_sha}`)"

            if ctype == "feat":
                sections["Added"].append(entry)
            elif ctype == "fix":
                sections["Fixed"].append(entry)
            elif ctype == "perf":
                sections["Performance Improvements"].append(entry)
            elif ctype == "revert" or re.match(r"^(remove|delete|drop)\b", desc, re.IGNORECASE):
                sections["Removed"].append(entry)
            elif ctype in ("refactor", "style", "build", "ci"):
                sections["Changed"].append(entry)
            else:
                sections["Internal Changes"].append(entry)
        else:
            if has_breaking:
                bump_level = "major"
            entry = f"- {subject} (`{short_sha}`)"
            if re.match(r"^(remove|delete|drop)\b", subject, re.IGNORECASE):
                sections["Removed"].append(entry)
            else:
                sections["Internal Changes"].append(entry)

    return bump_level, sections


def compute_next_version(current_tuple, bump_level):
    major, minor, patch = current_tuple
    if bump_level == "major":
        return (major + 1, 0, 0)
    if bump_level == "minor":
        return (major, minor + 1, 0)
    return (major, minor, patch + 1)


def render_release_markdown(version, release_date, sections):
    lines = [f"## {version} ({release_date})", ""]
    has_any = False

    for title, items in sections.items():
        if not items:
            continue
        has_any = True
        lines.append(f"### {title}")
        lines.extend(items)
        lines.append("")

    if not has_any:
        lines.append("### Internal Changes")
        lines.append("- Maintenance release with no user-facing commit entries.")
        lines.append("")

    return "\n".join(lines).strip() + "\n"


def update_changelog_file(changelog_path, new_block):
    header = (
        "# Changelog\n\n"
        "All notable changes to ZygoteX are documented in this file.\n\n"
    )

    if changelog_path.exists():
        existing = changelog_path.read_text(encoding="utf-8")
        if existing.startswith("# Changelog"):
            parts = existing.split("\n## ", 1)
            if len(parts) == 2:
                updated = f"{header}{new_block}\n## {parts[1]}"
            else:
                updated = f"{header}{new_block}"
        else:
            updated = f"{header}{new_block}\n{existing}"
    else:
        updated = f"{header}{new_block}"

    changelog_path.write_text(updated, encoding="utf-8")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--override", default="auto", choices=["auto", "major", "minor", "patch"])
    parser.add_argument("--github-output", default=os.environ.get("GITHUB_OUTPUT", ""))
    args = parser.parse_args()

    last_tag, current_tuple = get_latest_tag()
    commits = get_commits_since(last_tag)
    detected_bump, sections = classify_commits(commits)

    bump = detected_bump if args.override == "auto" else args.override
    next_tuple = compute_next_version(current_tuple, bump)

    while tag_exists(f"v{next_tuple[0]}.{next_tuple[1]}.{next_tuple[2]}"):
        next_tuple = (next_tuple[0], next_tuple[1], next_tuple[2] + 1)

    version = f"v{next_tuple[0]}.{next_tuple[1]}.{next_tuple[2]}"
    version_code = next_tuple[0] * 10000 + next_tuple[1] * 100 + next_tuple[2]
    release_date = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d")

    release_md = render_release_markdown(version, release_date, sections)
    Path("/tmp/release_notes.md").write_text(release_md, encoding="utf-8")
    update_changelog_file(Path("CHANGELOG.md"), release_md)

    print(f"Previous tag : {last_tag or 'none'}")
    print(f"Next version : {version} (versionCode={version_code})")

    if args.github_output:
        with open(args.github_output, "a", encoding="utf-8") as fh:
            fh.write(f"version={version}\n")
            fh.write(f"version_code={version_code}\n")


if __name__ == "__main__":
    main()
