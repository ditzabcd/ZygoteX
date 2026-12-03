ZygoteX CI/CD replacement files

Replace/add these files in the repository:

1. .github/workflows/ci-release.yml
2. .github/workflows/ci-build.yml
3. .github/workflows/ci-notify.yml
4. .github/workflows/scripts/package_module.sh
5. .github/workflows/scripts/notify_telegram.sh
6. .github/workflows/scripts/version_and_changelog.py
7. common.mk

The three workflow files are connected as reusable workflows:
- ci-release.yml is the main entry point
- ci-build.yml is called by ci-release.yml
- ci-notify.yml is called at the end, including failure/cancellation

The build uses Android NDK 29.0.13113456 and passes the variables the Makefiles actually consume:
VER_NAME, VER_CODE, ANDROID_HOME, NDK_VERSION, NDK_PATH, API_LEVEL, ARCHS.

Required repository secrets for Telegram:
- TELEGRAM_BOT_TOKEN
- TELEGRAM_CHAT_ID

Telegram secrets are optional. If either is absent, notification is skipped.

GitHub Actions permissions:
- contents: write is required for changelog commit, tag, and GitHub Release.
- Ensure repository Actions settings allow GITHUB_TOKEN to write repository contents.

Before pushing, verify the existing repository paths match the listed paths.
