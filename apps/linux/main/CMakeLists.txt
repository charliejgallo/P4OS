idf_component_register(
    SRCS "linux.c" "lnx_files.c" "lnx_run.c" "lnx_ui.c" "lnx_term.c" "lnx_view.c" "lnx_kbd.c"
         "../core/rv32_cpu.c" "../core/rv32_dev.c" "../core/rv32_virtio.c" "../core/rv32_fdt.c"
    INCLUDE_DIRS "." "../core"
    REQUIRES lvgl
)
