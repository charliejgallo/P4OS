idf_component_register(
    SRCS "charla.c" "ch_data.c" "ch_net.c" "ch_view.c" "ch_voice.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
