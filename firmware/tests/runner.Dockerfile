# Test runner image — all tools needed by system/load tests on a Linux base.
# Used by docker-compose.test.yml.  Project is bind-mounted at /project.
FROM debian:bookworm-slim

RUN apt-get update -qq && apt-get install -y -q --no-install-recommends \
    bash \
    curl \
    xxd \
    openssl \
    ca-certificates \
    mosquitto \
    mosquitto-clients \
    socat \
    netcat-openbsd \
    lsof \
    iproute2 \
    procps \
    wireguard-tools \
    docker.io \
    python3 \
    python3-pip \
    python3-venv \
    && rm -rf /var/lib/apt/lists/*

# Python tools for test helpers and NVS generation
RUN python3 -m pip install --break-system-packages --no-cache-dir \
    paho-mqtt \
    requests \
    pyserial \
    cryptography \
    esptool \
    esp-idf-nvs-partition-gen

WORKDIR /project

CMD ["bash"]
