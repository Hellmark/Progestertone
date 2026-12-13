idf_component_register(SRCS "main.c" "nes_synth.cpp" "gb_synth.cpp" "chips.cpp" "perform.cpp" "controls.c" "audio_out.c" "trs_midi_in.c" "knobs.c" "ble_midi.c" "panel.c"
                       "usb_device.c" "usb_midi_host.c" "menu.c" "panel_board.c"
                       INCLUDE_DIRS "."
                       REQUIRES midi_core esp_driver_i2s esp_driver_uart esp_driver_gpio esp_driver_i2c esp_driver_pcnt esp_driver_spi esp_lcd esp_adc bt nvs_flash esp_timer)
