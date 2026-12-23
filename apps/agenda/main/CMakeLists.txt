idf_component_register(
    SRCS "agenda.c" "agd_util.c" "agd_tz.c" "agd_zones.c" "agd_rule.c" "agd_model.c" "agd_ics.c" "agd_vcf.c"
         "agd_store.c" "agd_remind.c" "agd_portal.c"
         "agd_ui.c" "agd_ui_views.c" "agd_ui_tasks.c" "agd_ui_edit.c" "agd_ui_set.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
