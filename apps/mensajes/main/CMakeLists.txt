# The .so takes every .c under main/ (opus/ and webp/ included) through project_so()'s
# GLOB_RECURSE; this list is the normal component build's, which only needs
# to compile.
idf_component_register(
    SRCS "mensajes.c" "mj_api.c" "mj_crypto.c" "mj_img.c" "mj_libgcc.c" "mj_mtp.c" "mj_ogg.c" "mj_port.c" "mj_store.c" "mj_tinfl.c"
         "mj_tl.c" "mj_ui_chat.c" "mj_ui_list.c" "mj_ui_login.c" "mj_ui_util.c" "mj_voice.c" "mj_web.c" "mj_webp.c" "tl_schema.c"
    INCLUDE_DIRS "." "opus/include" "webp"
    REQUIRES lvgl
)
