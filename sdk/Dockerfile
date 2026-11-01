# seamless-point Yocto SDK build container. Context must contain only sdk.sh (the SDK installer).
FROM ubuntu:22.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        python3 xz-utils file make ca-certificates \
    && rm -rf /var/lib/apt/lists/*
RUN --mount=type=bind,source=sdk.sh,target=/tmp/sdk.sh \
    sh /tmp/sdk.sh -y -d /opt/sp-sdk
ARG USER_ID=1000
ARG GROUP_ID=1000
RUN groupadd -g "${GROUP_ID}" builder 2>/dev/null || true \
    && useradd -m -u "${USER_ID}" -g "${GROUP_ID}" -s /bin/bash builder
USER builder
