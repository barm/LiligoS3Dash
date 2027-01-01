#!/bin/sh
# Compile and run the host-side sanity check (no ESP-IDF needed).
set -e
cd "$(dirname "$0")/.."
g++ -std=c++17 -Wall -Wextra -DS3DASH_HOST_TEST \
    -Imain -Imain/views \
    tools/host_check.cpp \
    main/gfx_canvas.cpp \
    main/dash_data.cpp \
    main/views/DashMountedView.cpp \
    main/views/SteeringWheelMountedView.cpp \
    main/views/ConnectingView.cpp \
    -o /tmp/s3dash_host_check
/tmp/s3dash_host_check
