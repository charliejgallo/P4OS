# The machine is core/ (a library of its own, ../CMakeLists.txt); these are
# the app's files. tools/sthost.c runs the machine on the Mac.
idf_component_register(
    SRCS "atarist.c" "ats_port.c" "ats_files.c" "ats_pack.c" "ats_zip.c" "ats_tinfl.c" "ats_run.c" "ats_view.c"
         "ats_kbd.c" "ats_game.c" "ats_menu.c" "ats_lib.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
