/*
 * P4OS - Markdown on the screen: draws what md_read.c read, with LVGL and
 * the system's fonts. The other half of the reusable pair: it knows nothing
 * of GitHub, and asks the app for what is the app's (where a link leads,
 * the pixels of a picture, a code block drawn its own way).
 *
 * The view is a column of ordinary objects inside 'parent', which is what
 * scrolls. It goes with its parent: when the objects are deleted, so is it.
 * A long text is built a few blocks at a time, from a timer.
 */
#pragma once

#include "lvgl.h"
#include "md_read.h"

typedef struct mdv mdv_t;

typedef struct {
    void *ctx;
    void (*link)(void *ctx, const char *url);
    /* A picture: ask for it and answer later with mdv_image(), by the view's
     * id. false: it will not come, its words stay. */
    bool (*image)(void *ctx, uint32_t view, int i, const char *url, int max_w, int max_h);
    void (*free_px)(void *px);
    /* A code block; NULL (the function or its answer): plain */
    lv_obj_t *(*code)(void *ctx, lv_obj_t *parent, const char *text, uint32_t n, const char *lang, int32_t w);
    int32_t   w;                /* the column's width */
    lv_obj_t *scroller;         /* what scrolls, to come back to... */
    int32_t   scroll;           /* ...this place once it is tall enough */
} mdv_opt_t;

/* 'doc' stays the caller's, and has to outlive the view */
lv_obj_t *mdv_new(lv_obj_t *parent, const mdr_doc_t *doc, const mdv_opt_t *o);
/* The pixels (RGB565, taken over) of picture i of the view 'id'; px NULL: it
 * could not be had. A view that is gone frees them with 'free_px'. */
void mdv_image(uint32_t id, int i, void *px, int w, int h, void (*free_px)(void *));
