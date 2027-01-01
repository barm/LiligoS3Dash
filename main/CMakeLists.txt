idf_component_register(SRCS "main.cpp" "ble_client.cpp" "dash_data.cpp" "display.cpp" "sprite.cpp" "gauges.cpp" "input.cpp" "touch.cpp" "views/connecting_view.cpp" "views/dash_view.cpp"
                    INCLUDE_DIRS "."
                    REQUIRES bt driver nvs_flash esp_timer
                    PRIV_REQUIRES esp_app_format)
