#!/bin/sh
# Compile and run the host-side sanity check (no ESP-IDF needed), once
# for each board's screen size.
set -e
cd "$(dirname "$0")/.."
for board in LONG AMOLED_191; do
    echo "== $board"
    g++ -O2 -std=c++17 -Wall -Wextra -DS3DASH_HOST_TEST -DCONFIG_S3DASH_BOARD_$board=1 \
        -Imain -Imain/views \
        tools/host_check.cpp \
        main/sprite.cpp \
        main/gauges.cpp \
        main/dash_data.cpp \
        main/views/dash_view.cpp \
        main/views/connecting_view.cpp \
        -o /tmp/s3dash_host_check_$board
    /tmp/s3dash_host_check_$board
done
