#!/bin/bash
# Job-started hook of the trusted frank-sdk runners (rbx1-frank-sdk-1..3, user
# frank-ci): ACTIONS_RUNNER_HOOK_JOB_STARTED in their .env. A workflow can name
# any runner label, and a pull request runs its own copy of the workflow, so
# the runner itself refuses everything but a push to main (merged code). The
# rest goes to the throwaway containers (label frank-sdk-pr).
if [ "${GITHUB_EVENT_NAME:-}" = push ] && [ "${GITHUB_REF:-}" = refs/heads/main ]; then
    exit 0
fi
echo "::error::trusted frank-sdk runner: only pushes to main run here, not ${GITHUB_EVENT_NAME:-?} ${GITHUB_REF:-?} (use runs-on frank-sdk-pr)"
exit 1
