#! /bin/sh
# build-native.sh — Build using a locally-installed ESP-IDF (requires activate.sh).
# For most users, prefer ./build.sh which uses Docker and needs no local IDF.
export IDF_CCACHE_ENABLE=1
rm -rf build sdkconfig
idf.py set-target esp32c6
idf.py build
