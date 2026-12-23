/*
 * P4OS - Markdown, read into blocks. On its own: C and nothing else, so any
 * app can carry it (copy md_read.c and md_read.h; md_view.c draws it with
 * LVGL). Made for the GitHub client, with a small web reader in mind.
 *
 * It reads the Markdown people write (GitHub's: tables, task lists,
 * strikethrough, bare addresses, fenced code) and the HTML that READMEs are
 * full of: <img>, <a>, <br>, headings, entities, comments. The tags it does
 * not know are dropped and their text stays; nothing is ever run or fetched.
 *
 * The text is somebody else's. It never fails on what it is given: broken
 * marks are text, the input is cut at MDR_IN_MAX, the output at
 * MDR_BLOCK_MAX blocks, and no construction takes more than time in
 * proportion to its length.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MDR_IN_MAX    (1024u * 1024)
#define MDR_BLOCK_MAX 12000
#define MDR_LINK_MAX  4000
#define MDR_COL_MAX   16

enum { MDR_BOLD = 1, MDR_ITAL = 2, MDR_STRIKE = 4, MDR_MONO = 8, MDR_LINK = 16, MDR_IMAGE = 32 };

/* A run of text in one style. An IMAGE's text is what it says instead of
 * the picture and its link the picture's address; 'link2' is where a
 * picture inside a link leads. */
typedef struct {
    const char *text;           /* NUL-terminated */
    uint32_t    len;
    int16_t     link, link2;    /* into mdr_doc_t.link, -1 none */
    uint8_t     style;
} mdr_span_t;

typedef struct {
    mdr_span_t *sp;
    int         n;
} mdr_text_t;

typedef enum { MDR_P, MDR_H, MDR_LI, MDR_CODE, MDR_TABLE, MDR_HR } mdr_type_t;

typedef struct {
    uint8_t    type;
    uint8_t    level;           /* a heading's, 1 to 6 */
    uint8_t    quote;           /* how many > deep */
    uint8_t    depth;           /* the list it is in, 0 none, 1 the outer one */
    int8_t     task;            /* -1 not one, 0 to do, 1 done */
    uint8_t    cols;            /* a table's */
    uint16_t   rows;            /* the first is its head */
    int32_t    number;          /* an item's, -1 for a bullet */
    bool       center;
    mdr_text_t t;
    mdr_text_t *cell;           /* rows * cols */
    char       align[MDR_COL_MAX];      /* 'l' 'c' 'r' */
    const char *code;           /* CODE's text */
    uint32_t   code_len;
    char       lang[20];
} mdr_block_t;

typedef struct {
    mdr_block_t *b;
    int          n, cap;
    char       **link;
    int          nlink, caplink;
    bool         cut;           /* there was more */
    void        *arena;
} mdr_doc_t;

/* github: "#12", "owner/name#12" and "@somebody" become links to
 * "gh:#12", "gh:owner/name#12" and "gh:@somebody". NULL without memory. */
mdr_doc_t *mdr_read(const char *text, size_t n, bool github);
void       mdr_free(mdr_doc_t *d);
