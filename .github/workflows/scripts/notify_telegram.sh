#!/usr/bin/env bash
set -euo pipefail

# Never enable shell command tracing so secrets are never printed to runner logs.
set +x

if [ -z "${TELEGRAM_BOT_TOKEN:-}" ] || [ -z "${TELEGRAM_CHAT_ID:-}" ]; then
  echo "Telegram credentials not configured; skipping notification for stage '${NOTIFY_STAGE:-unknown}'."
  exit 0
fi

EVENT_TIME_UTC="$(date -u '+%Y-%m-%d %H:%M:%S UTC')"
EVENT_TIME_WIB="$(TZ='Asia/Jakarta' date '+%Y-%m-%d %H:%M:%S WIB')"
export EVENT_TIME_UTC EVENT_TIME_WIB

PAYLOAD="$(python3 - <<'PY'
import html
import json
import os

def env(key: str, default: str = "-") -> str:
    val = os.environ.get(key, "").strip()
    return val if val else default

stage = env("NOTIFY_STAGE", "Update")
status = env("NOTIFY_STATUS", "Unknown")
details = env("NOTIFY_DETAILS", "")

project = env("PROJECT_NAME", "ZygoteX")
workflow = env("GITHUB_WORKFLOW", "CI")
event_type = env("GITHUB_EVENT_NAME", "-")
branch = env("BRANCH_NAME", env("GITHUB_REF_NAME", "-"))
full_sha = env("GITHUB_SHA", "")
short_sha = env("SHORT_SHA", full_sha[:7] if full_sha else "-")
commit_msg = env("COMMIT_MSG", "-")
actor = env("GITHUB_ACTOR", "-")
run_number = env("GITHUB_RUN_NUMBER", "-")
run_attempt = env("GITHUB_RUN_ATTEMPT", "1")
time_utc = env("EVENT_TIME_UTC", "-")
time_wib = env("EVENT_TIME_WIB", "-")

server_url = env("GITHUB_SERVER_URL", "https://github.com")
repo = env("GITHUB_REPOSITORY", "")
run_id = env("GITHUB_RUN_ID", "")
run_url = f"{server_url}/{repo}/actions/runs/{run_id}" if (repo and run_id) else server_url

lines = [
    f"<b>{html.escape(project)} — {html.escape(stage)}</b>",
    f"<b>Status:</b> {html.escape(status)}",
    f"<b>Workflow:</b> {html.escape(workflow)} (#{html.escape(run_number)}, attempt {html.escape(run_attempt)})",
    f"<b>Event:</b> <code>{html.escape(event_type)}</code>",
    f"<b>Branch:</b> <code>{html.escape(branch)}</code>",
    f"<b>Commit:</b> <code>{html.escape(short_sha)}</code> — {html.escape(commit_msg)}",
    f"<b>Actor:</b> {html.escape(actor)}",
    f"<b>Time:</b> {html.escape(time_wib)} ({html.escape(time_utc)})",
]

if details and details != "-":
    lines.append(f"<b>Info:</b> {html.escape(details)}")

lines.append(f"<a href=\"{html.escape(run_url, quote=True)}\">Open GitHub Actions Run</a>")

payload = {
    "chat_id": os.environ["TELEGRAM_CHAT_ID"].strip(),
    "text": "\n".join(lines),
    "parse_mode": "HTML",
    "disable_web_page_preview": True,
}

print(json.dumps(payload))
PY
)"

HTTP_CODE="$(
  curl -sS -o /tmp/tg_response.json -w "%{http_code}" \
    --connect-timeout 10 \
    --max-time 15 \
    -X POST "https://api.telegram.org/bot${TELEGRAM_BOT_TOKEN}/sendMessage" \
    -H "Content-Type: application/json" \
    -d "${PAYLOAD}" || echo "000"
)"

if [ "${HTTP_CODE}" != "200" ]; then
  echo "Warning: Telegram notification for '${NOTIFY_STAGE:-unknown}' returned HTTP ${HTTP_CODE}."
else
  echo "Telegram notification sent: ${NOTIFY_STAGE:-unknown}"
fi

rm -f /tmp/tg_response.json
exit 0
