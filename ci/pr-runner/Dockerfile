# frank-sdk PR runner: one throwaway container per job (ci/pr-runner/README.md).
# The same toolchain as the trusted runners (rbx1 /opt/frank-ci): Debian 12's
# arm-none-eabi GCC 12.2, Pico SDK 2.2.0 (tinyusb only), picotool 2.2.0 built.
FROM debian:12

ARG RUNNER_VERSION=2.339.0
ARG PICO_SDK_TAG=2.2.0
ARG PICOTOOL_TAG=2.2.0

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        ca-certificates curl git jq \
        build-essential cmake ninja-build pkg-config python3 python3-yaml \
        gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib \
        libusb-1.0-0-dev libsdl2-dev \
    && rm -rf /var/lib/apt/lists/*

RUN git clone --depth 1 --branch ${PICO_SDK_TAG} https://github.com/raspberrypi/pico-sdk /opt/frank-ci/pico-sdk \
    && git -C /opt/frank-ci/pico-sdk submodule update --init --depth 1 lib/tinyusb \
    && git clone --depth 1 --branch ${PICOTOOL_TAG} https://github.com/raspberrypi/picotool /tmp/picotool \
    && cmake -S /tmp/picotool -B /tmp/picotool/b -G Ninja -DPICO_SDK_PATH=/opt/frank-ci/pico-sdk \
        -DPICOTOOL_FLAT_INSTALL=1 -DCMAKE_INSTALL_PREFIX=/opt/frank-ci/picotool \
    && cmake --build /tmp/picotool/b --target install \
    && rm -rf /tmp/picotool

# the runner, as an unprivileged user; jobs never get root (no sudo in the image)
RUN useradd -m -u 1000 runner \
    && mkdir /home/runner/actions-runner \
    && curl -fsSL https://github.com/actions/runner/releases/download/v${RUNNER_VERSION}/actions-runner-linux-x64-${RUNNER_VERSION}.tar.gz \
        | tar -xz -C /home/runner/actions-runner \
    && /home/runner/actions-runner/bin/installdependencies.sh \
    && rm -rf /var/lib/apt/lists/* \
    && chown -R runner:runner /home/runner

ENV PICO_SDK_PATH=/opt/frank-ci/pico-sdk \
    picotool_DIR=/opt/frank-ci/picotool/picotool \
    RUNNER_ALLOW_RUNASROOT=0
USER runner
WORKDIR /home/runner/actions-runner
# the one-job registration comes in ACTIONS_RUNNER_INPUT_JITCONFIG (never argv)
ENTRYPOINT ["./run.sh"]
