idf_component_register(SRCS "main.c" "anduril.c" "head_link.c" "link_proto.c" "fastcon.c" "light.c" "lyrics_view.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_lcd esp_driver_spi esp_driver_ledc esp_driver_uart esp_driver_gpio esp_timer bt nvs_flash
                       EMBED_FILES "anduril.bin" "lyrics_font.bin")
