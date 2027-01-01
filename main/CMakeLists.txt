idf_component_register(SRCS "S3Dash.cpp" "ble.cpp" "dash_data.cpp" "display.cpp" "gfx_canvas.cpp" "views/ConnectingView.cpp" "views/SteeringWheelMountedView.cpp" "views/DashMountedView.cpp"
                    INCLUDE_DIRS "."
                    REQUIRES bt driver esp_lcd nvs_flash esp_timer)
