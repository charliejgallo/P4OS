idf_component_register(
    SRCS "cel_ui.c" "cel_ui_info.c" "cel_ui_log.c" "cel_ui_shell.c" "cel_ui_files.c" "cel_ui_screen.c"
         "cel_adb.c" "cel_sync.c" "cel_fb.c" "cel_job.c" "cel_rsa.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
