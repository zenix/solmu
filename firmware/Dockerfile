# IoT Edge Gateway — Docker build image
# Uses official ESP-IDF image; no toolchain install step.
# Mount project at /project and run: set-target esp32c6 + build.
FROM espressif/idf:v5.5.3

WORKDIR /project

ENV IDF_CCACHE_ENABLE=1

# Default: set target (idempotent) then build. Override with e.g. idf.py menuconfig.
CMD ["/bin/bash", "-c", "idf.py set-target esp32c6 && idf.py build"]
