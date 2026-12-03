#!/usr/bin/env bash
set -euo pipefail
set +x

if [[ -z "${TELEGRAM_BOT_TOKEN:-}" || -z "${TELEGRAM_CHAT_ID:-}" ]]; then
  echo "Telegram secrets are not configured; notification skipped."
  exit 0
fi

EVENT_TIME_UTC="$(date -u '+%Y-%m-%d %H:%M:%S UTC')"
EVENT_TIME_WIB="$(TZ='Asia/Jakarta' date '+%Y-%m-%d %H:%M:%S WIB')"
export EVENT_TIME_UTC EVENT_TIME_WIB

PAYLOAD="$(python3 - <<'PY'
import html
import json
import os

def env(key, default="-"):
    value = os.environ.get(key, "").strip()
    return value if value else default

project = env("PROJECT_NAME", "ZygoteX")
stage = env("NOTIFY_STAGE", "CI/CD")
status = env("NOTIFY_STATUS", "UNKNOWN")
details = env("NOTIFY_DETAILS", "")
workflow = env("GITHUB_WORKFLOW", "GitHub Actions")
event = env("GITHUB_EVENT_NAME")
branch = env("BRANCH_NAME", env("GITHUB_REF_NAME"))
sha = env("GITHUB_SHA", "")
short_sha = sha[:7] if sha else "-"
actor = env("GITHUB_ACTOR")
run_number = env("GITHUB_RUN_NUMBER")
attempt = env("GITHUB_RUN_ATTEMPT", "1")
server = env("GITHUB_SERVER_URL", "https://github.com")
repo = env("GITHUB_REPOSITORY", "")
run_id = env("GITHUB_RUN_ID", "")
run_url = f"{server}/{repo}/actions/runs/{run_id}" if repo and run_id else server

lines = [
    f"<b>{html.escape(project)} — {html.escape(stage)}</b>",
    f"<b>Status:</b> {html.escape(status)}",
    f"<b>Workflow:</b> {html.escape(workflow)} (#{html.escape(run_number)}, attempt {html.escape(attempt)})",
    f"<b>Event:</b> <code>{html.escape(event)}</code>",
    f"<b>Branch:</b> <code>{html.escape(branch)}</code>",
    f"<b>Commit:</b> <code>{html.escape(short_sha)}</code>",
    f"<b>Actor:</b> {html.escape(actor)}",
    f"<b>Time:</b> {html.escape(env('EVENT_TIME_WIB'))} ({html.escape(env('EVENT_TIME_UTC'))})",
]
if details:
    lines.append(f"<b>Info:</b> {html.escape(details)}")
lines.append(f'<a href="{html.escape(run_url, quote=True)}">Open GitHub Actions Run</a>')

print(json.dumps({
    "chat_id": os.environ["TELEGRAM_CHAT_ID"].strip(),
    "text": "\n".join(lines),
    "parse_mode": "HTML",
    "disable_web_page_preview": True,
}))
PY
)"

HTTP_CODE="$(
  curl -sS -o /tmp/zygotex-telegram-response.json -w "%{http_code}" \
    --connect-timeout 10 \
    --max-time 20 \
    -X POST "https://api.telegram.org/bot${TELEGRAM_BOT_TOKEN}/sendMessage" \
    -H "Content-Type: application/json" \
    -d "$PAYLOAD" || echo "000"
)"

if [[ "$HTTP_CODE" != "200" ]]; then
  echo "::warning::Telegram API returned HTTP ${HTTP_CODE}; pipeline result will not be changed."
else
  echo "Telegram notification sent."
fi

rm -f /tmp/zygotex-telegram-response.json
exit 0
