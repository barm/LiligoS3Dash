#!/bin/sh
# Compile and run the host-side sanity check (no ESP-IDF needed).
set -e
cd "$(dirname "$0")/.."
g++ -std=c++17 -Wall -Wextra -DS3DASH_HOST_TEST \
    -Imain -Imain/views \
    tools/host_check.cpp \
    main/sprite.cpp \
    main/gauges.cpp \
    main/dash_data.cpp \
    main/views/dash_view.cpp \
    main/views/connecting_view.cpp \
    -o /tmp/s3dash_host_check
/tmp/s3dash_host_check
