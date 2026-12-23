/*
 * P4OS - GitHub client: the widget for a text by lines: code, a diff, a log
 * (gh_view.c). One object that draws only the lines on the screen, so a
 * log of 60000 lines costs what a page does.
 */
#pragma once

#include "gh.h"
#include "lvgl.h"

typedef struct {
    bool    numbers;            /* the gutter with the lines' numbers */
    bool    small;              /* 18 px, or 22 */
    bool    inline_;            /* as tall as its text, scrolls only sideways: inside a page */
    int32_t w, h;
    int32_t sx, sy;             /* where it was */
} ghv_opt_t;

/* 'l' stays the caller's unless 'own', and outlives the widget */
lv_obj_t *ghv_new(lv_obj_t *parent, gh_lines_t *l, bool own, const ghv_opt_t *o);
void ghv_goto(lv_obj_t *v, int line, bool anim);        /* in the upper third, and marked */
int  ghv_top(lv_obj_t *v);                              /* the first line on the screen */
void ghv_scroll(lv_obj_t *v, int lines, int cols);      /* the keyboard's arrows */
void ghv_pages(lv_obj_t *v, int pages);
int32_t ghv_line_h(lv_obj_t *v);
