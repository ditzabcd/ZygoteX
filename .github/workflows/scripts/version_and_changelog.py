#!/usr/bin/env python3
import argparse
import datetime
import os
import re
import subprocess
from pathlib import Path


def run_git(args):
    result = subprocess.run(
        ["git", *args],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=False,
    )
    return result.returncode, result.stdout.strip(), result.stderr.strip()


def get_latest_tag():
    code, output, _ = run_git(
        ["tag", "--list", "v[0-9]*.[0-9]*.[0-9]*", "--sort=-version:refname"]
    )
    if code == 0 and output:
        for tag in output.splitlines():
            match = re.fullmatch(r"v(\d+)\.(\d+)\.(\d+)", tag.strip())
            if match:
                return tag.strip(), tuple(map(int, match.groups()))
    return None, (0, 0, 0)


def tag_exists(tag_name):
    code, output, _ = run_git(["tag", "--list", tag_name])
    return code == 0 and tag_name in output.splitlines()


def get_commits_since(last_tag):
    revision = f"{last_tag}..HEAD" if last_tag else "HEAD"
    code, output, _ = run_git([
        "log", revision, "--no-merges",
        "--pretty=format:%H%x1f%s%x1f%b%x1e",
    ])
    if code != 0 or not output:
        return []

    commits = []
    for raw in output.split("\x1e"):
        raw = raw.strip()
        if not raw:
            continue
        parts = raw.split("\x1f")
        sha = parts[0].strip()
        subject = parts[1].strip() if len(parts) > 1 else ""
        body = parts[2].strip() if len(parts) > 2 else ""
        if "[skip ci]" not in subject.lower():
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
    conventional = re.compile(r"^([a-zA-Z]+)(?:\(([^)]+)\))?(!)?:\s*(.+)$")

    for sha, subject, body in commits:
        short_sha = sha[:7]
        breaking = (
            "BREAKING CHANGE:" in body
            or "BREAKING-CHANGE:" in body
        )
        match = conventional.match(subject)

        if match:
            commit_type, scope, bang, description = match.groups()
            commit_type = commit_type.lower()
            description = description.strip()

            if bang == "!" or breaking:
                bump_level = "major"
            elif commit_type == "feat" and bump_level != "major":
                bump_level = "minor"

            prefix = f"**{scope}**: " if scope else ""
            entry = f"- {prefix}{description} (`{short_sha}`)"

            if commit_type == "feat":
                sections["Added"].append(entry)
            elif commit_type == "fix":
                sections["Fixed"].append(entry)
            elif commit_type == "perf":
                sections["Performance Improvements"].append(entry)
            elif commit_type == "revert" or re.match(
                r"^(remove|delete|drop)\b", description, re.IGNORECASE
            ):
                sections["Removed"].append(entry)
            elif commit_type in ("refactor", "style", "build", "ci"):
                sections["Changed"].append(entry)
            else:
                sections["Internal Changes"].append(entry)
        else:
            if breaking:
                bump_level = "major"
            entry = f"- {subject} (`{short_sha}`)"
            target = (
                "Removed"
                if re.match(r"^(remove|delete|drop)\b", subject, re.IGNORECASE)
                else "Internal Changes"
            )
            sections[target].append(entry)

    return bump_level, sections


def compute_next_version(current, bump):
    major, minor, patch = current
    if bump == "major":
        return major + 1, 0, 0
    if bump == "minor":
        return major, minor + 1, 0
    return major, minor, patch + 1


def render_release_markdown(version, date, sections):
    lines = [f"## {version} ({date})", ""]
    populated = False

    for title, entries in sections.items():
        if entries:
            populated = True
            lines.extend([f"### {title}", *entries, ""])

    if not populated:
        lines.extend([
            "### Internal Changes",
            "- Maintenance release with no user-facing commit entries.",
            "",
        ])

    return "\n".join(lines).strip() + "\n"


def update_changelog(path, release_block):
    header = (
        "# Changelog\n\n"
        "All notable changes to ZygoteX are documented in this file.\n\n"
    )

    if path.exists():
        current = path.read_text(encoding="utf-8")
        if current.startswith("# Changelog"):
            parts = current.split("\n## ", 1)
            updated = (
                f"{header}{release_block}\n## {parts[1]}"
                if len(parts) == 2
                else f"{header}{release_block}"
            )
        else:
            updated = f"{header}{release_block}\n{current}"
    else:
        updated = f"{header}{release_block}"

    path.write_text(updated, encoding="utf-8")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--override",
        default="auto",
        choices=["auto", "major", "minor", "patch"],
    )
    parser.add_argument(
        "--github-output",
        default=os.environ.get("GITHUB_OUTPUT", ""),
    )
    args = parser.parse_args()

    last_tag, current = get_latest_tag()
    commits = get_commits_since(last_tag)
    detected, sections = classify_commits(commits)
    bump = detected if args.override == "auto" else args.override
    next_version = compute_next_version(current, bump)

    while tag_exists(
        f"v{next_version[0]}.{next_version[1]}.{next_version[2]}"
    ):
        next_version = (
            next_version[0],
            next_version[1],
            next_version[2] + 1,
        )

    version = f"v{next_version[0]}.{next_version[1]}.{next_version[2]}"
    version_code = (
        next_version[0] * 10000
        + next_version[1] * 100
        + next_version[2]
    )
    release_date = datetime.datetime.now(
        datetime.timezone.utc
    ).strftime("%Y-%m-%d")

    notes = render_release_markdown(version, release_date, sections)
    Path("/tmp/release_notes.md").write_text(notes, encoding="utf-8")
    update_changelog(Path("CHANGELOG.md"), notes)

    print(f"Previous tag: {last_tag or 'none'}")
    print(f"Next version: {version} (versionCode={version_code})")

    if args.github_output:
        with open(args.github_output, "a", encoding="utf-8") as output:
            output.write(f"version={version}\n")
            output.write(f"version_code={version_code}\n")


if __name__ == "__main__":
    main()
