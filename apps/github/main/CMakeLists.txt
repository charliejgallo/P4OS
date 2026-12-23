idf_component_register(
    SRCS "github.c" "gh_util.c" "gh_json.c" "gh_rules.c" "gh_hl.c" "gh_lines.c" "md_read.c"
         "gh_http.c" "gh_tinfl.c" "gh_cache.c" "gh_store.c" "gh_api.c" "gh_watch.c" "gh_web.c"
         "gh_ui.c" "md_view.c" "gh_view.c" "gh_scr_home.c" "gh_scr_list.c" "gh_scr_repo.c"
         "gh_scr_item.c" "gh_scr_run.c" "gh_scr_conf.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
