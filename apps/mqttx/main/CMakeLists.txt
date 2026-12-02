idf_component_register(
    SRCS "mqttx.c" "mqx_util.c" "mqx_cfg.c" "mqx_link.c" "mqx_broker.c" "mqx_store.c"
         "mqx_ui.c" "mqx_ui_tree.c" "mqx_ui_pub.c" "mqx_ui_broker.c" "mqx_ui_conn.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
