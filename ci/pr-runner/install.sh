#!/bin/bash
# frank-sdk PR runner: install or update on rbx1, as root, from this directory.
#   sudo ./install.sh            the image, the firewall, the slots
#   the token: /etc/frank-sdk-pr/token (README.md), before the first start
set -euo pipefail
cd "$(dirname "$0")"
SLOTS=${SLOTS:-3}

install -m 755 frank-sdk-pr-slot frank-sdk-pr-firewall /usr/local/sbin/
install -d -m 700 /etc/frank-sdk-pr
install -m 644 blocked-hosts /etc/frank-sdk-pr/blocked-hosts
install -m 644 frank-sdk-pr-firewall.service frank-sdk-pr@.service /etc/systemd/system/

docker network inspect frank-sdk-pr >/dev/null 2>&1 ||
    docker network create --driver bridge --subnet 172.30.99.0/24 \
        -o com.docker.network.bridge.name=br-frank-sdk-pr \
        -o com.docker.network.bridge.enable_icc=false frank-sdk-pr
docker build --pull -t frank-sdk-pr:latest .

# the trusted runners: refuse everything but a push to main
install -d -m 755 /opt/frank-ci/hooks
install -m 755 trusted-job-started.sh /opt/frank-ci/hooks/job-started.sh
for env in /home/frank-ci/runners/frank-sdk-*/.env; do
    grep -q '^ACTIONS_RUNNER_HOOK_JOB_STARTED=' "$env" ||
        echo 'ACTIONS_RUNNER_HOOK_JOB_STARTED=/opt/frank-ci/hooks/job-started.sh' >> "$env"
done

systemctl daemon-reload
systemctl enable --now frank-sdk-pr-firewall.service
systemctl restart 'actions.runner.rh1tech-frank-sdk.rbx1-frank-sdk-*.service'
if [ -s /etc/frank-sdk-pr/token ]; then
    for i in $(seq 1 "$SLOTS"); do systemctl enable frank-sdk-pr@$i.service; systemctl restart frank-sdk-pr@$i.service; done
else
    echo "no /etc/frank-sdk-pr/token yet: the slots are not started"
fi
