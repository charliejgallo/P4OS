# The machine is core/ (a library of its own, ../CMakeLists.txt); these are
# the app's files. tools/amihost.c runs the machine on the Mac.
idf_component_register(
    SRCS "amigaapp.c" "am_port.c" "am_files.c" "am_zip.c" "am_tinfl.c" "am_run.c" "am_view.c" "am_kbd.c"
         "am_game.c" "am_menu.c" "am_lib.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
