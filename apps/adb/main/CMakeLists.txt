idf_component_register(
    SRCS "adb_ui.c" "adb_ui_info.c" "adb_ui_log.c" "adb_ui_shell.c" "adb_ui_files.c" "adb_ui_screen.c"
         "adb_conn.c" "adb_sync.c" "adb_fb.c" "adb_job.c" "adb_rsa.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
