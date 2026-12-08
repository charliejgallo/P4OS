/*
 * P4OS - Charla (aos.charla): a chat with language models on the network.
 * ch.h has the whole picture; this file is the screen around the
 * conversation: the bar, what is typed, the sheets (conversations,
 * settings, one service) and the timer that reads the answer as it comes.
 */
#include "ch.h"

#include "aos_fonts.h"
#include "aos_icon_ops.h"
#include "aos_sys_glyphs.h"

/* Two speech bubbles, the front one with three dots. */
static const uint8_t CH_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,  10, -12, 52, 38, 12,         AIC_C_TEXT, 120),   /* back bubble  */
    AIC_RECT(AIC_CENTER, -16,  22, 12, 10,  3,         AIC_C_TEXT, 255),   /* tail         */
    AIC_RECT(AIC_CENTER,  -6,   6, 60, 42, 14,         AIC_C_TEXT, 255),   /* front bubble */
    AIC_INTO,
    AIC_RECT(AIC_CENTER, -15, 0,  9,  9, AIC_CIRCLE,   AIC_C_BG,   255),
    AIC_RECT(AIC_CENTER,   0, 0,  9,  9, AIC_CIRCLE,   AIC_C_BG,   255),
    AIC_RECT(AIC_CENTER,  15, 0,  9,  9, AIC_CIRCLE,   AIC_C_BG,   255),
    AIC_OUT,
    AIC_END
};

typedef struct {
    const char *name;
    int         kind;
    const char *url;
    const char *model;
} ch_preset_t;

/* Where each service listens. The models are a start: "Ver modelos" asks
 * the service for its list. A computer of the LAN is named by the person. */
static const ch_preset_t PRESETS[] = {
    { "Anthropic", CH_KIND_ANTHROPIC, "https://api.anthropic.com/v1", "claude-opus-5-5" },
    { "OpenAI", CH_KIND_OPENAI, "https://api.openai.com/v1", "gpt-4.1-mini" },
    { "OpenRouter", CH_KIND_OPENAI, "https://openrouter.ai/api/v1", "openrouter/auto" },
    { "Groq", CH_KIND_OPENAI, "https://api.groq.com/openai/v1", "llama-3.3-70b-versatile" },
    { "Gemini", CH_KIND_OPENAI, "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-2.5-flash" },
    { "Mistral", CH_KIND_OPENAI, "https://api.mistral.ai/v1", "mistral-small-latest" },
    { "DeepSeek", CH_KIND_OPENAI, "https://api.deepseek.com/v1", "deepseek-chat" },
    { "Ollama", CH_KIND_OPENAI, "http://compu.local:11434/v1", "" },
    { "LM Studio", CH_KIND_OPENAI, "http://compu.local:1234/v1", "" },
    { N_("Otro (compatible con OpenAI)"), CH_KIND_OPENAI, "https://", "" },
};
#define N_PRESETS ((int)(sizeof PRESETS / sizeof PRESETS[0]))

static void build_ui(ch_t *c);
static void panel_close(ch_t *c);
static void open_settings(ch_t *c);
static void open_service(ch_t *c, int idx);
static bool svc_from_fields(ch_t *c);
void ch_models_done(ch_t *c, bool ok);
void ch_model_pick_cb(lv_event_t *e);

/* -------------------------------------------------------------------------- */
/* Small builders                                                              */

static lv_obj_t *icon_btn(lv_obj_t *parent, const char *sym, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 76, 76);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_color(l, AOS_C_ACCENT, 0);
    lv_obj_set_style_text_font(l, aos_font_body, 0);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static lv_obj_t *pill_btn(lv_obj_t *parent, const char *text, lv_color_t bg, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 72);
    lv_obj_set_style_pad_hor(b, 28, 0);
    lv_obj_set_style_radius(b, 36, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_font(l, aos_font_small, 0);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static lv_obj_t *caption(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, AOS_C_DIM, 0);
    lv_obj_set_style_text_font(l, aos_font_caption, 0);
    lv_obj_set_style_pad_top(l, 14, 0);
    return l;
}

/* -------------------------------------------------------------------------- */
/* The keyboard: one, floating at the bottom, for every field                  */

static void kb_hide(ch_t *c)
{
    if (!c->kb) return;
    lv_obj_add_flag(c->kb, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(c->kb, NULL);
    lv_obj_set_style_pad_bottom(c->col, 0, 0);
    if (c->panel_scroll) lv_obj_set_style_pad_bottom(c->panel_scroll, 24, 0);
}

static void kb_show(ch_t *c, lv_obj_t *ta)
{
    lv_keyboard_set_textarea(c->kb, ta);
    lv_obj_remove_flag(c->kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(c->kb);
    int32_t h = lv_obj_get_height(c->kb);
    if (c->panel) {
        lv_obj_set_style_pad_bottom(c->panel_scroll, h + 24, 0);
        lv_obj_update_layout(c->panel_scroll);
        lv_obj_scroll_to_view_recursive(ta, LV_ANIM_ON);
    } else {
        lv_obj_set_style_pad_bottom(c->col, h, 0);
        ch_view_bottom(c);
    }
}

static void ta_focus_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    kb_show(c, lv_event_get_target(e));
}

static void send_now(ch_t *c);

static void kb_event_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CANCEL) kb_hide(c);
    else if (code == LV_EVENT_READY) {
        bool chat = lv_keyboard_get_textarea(c->kb) == c->ta;
        kb_hide(c);
        if (chat && !c->panel) send_now(c);
    }
}

static lv_obj_t *field(ch_t *c, lv_obj_t *parent, const char *label, const char *value, const char *hint, bool one)
{
    caption(parent, label);
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_obj_set_width(ta, LV_PCT(100));
    lv_textarea_set_one_line(ta, one);
    if (!one) lv_obj_set_height(ta, 220);
    lv_obj_set_style_text_font(ta, aos_font_small, 0);
    lv_obj_set_style_bg_color(ta, AOS_C_CARD, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_radius(ta, 14, 0);
    lv_obj_set_style_text_color(ta, AOS_C_TEXT, 0);
    if (hint) lv_textarea_set_placeholder_text(ta, hint);
    if (value) lv_textarea_set_text(ta, value);
    lv_obj_add_event_cb(ta, ta_focus_cb, LV_EVENT_CLICKED, c);
    return ta;
}

/* -------------------------------------------------------------------------- */
/* The bar                                                                     */

static void bar_refresh(ch_t *c)
{
    if (!c->title_lbl) return;
    ch_set_label(c->title_lbl, c->title[0] ? c->title : _("Conversación nueva"));
    ch_svc_t *s = ch_svc_by_id(c, c->active);
    char sub[200];
    if (s) snprintf(sub, sizeof sub, "%s · %s", s->name, s->model[0] ? s->model : _("sin modelo"));
    else snprintf(sub, sizeof sub, "%s", _("Ningún servicio"));
    lv_label_set_text(c->sub_lbl, sub);
}

static void send_refresh(ch_t *c)
{
    lv_label_set_text(c->send_lbl, c->rq.id ? LV_SYMBOL_STOP : LV_SYMBOL_UP);
}

/* -------------------------------------------------------------------------- */
/* Reading out loud (aos_hal_say, the voices on the card)                      */

/* The language of a text, by its commonest words, among the voices the
 * card has; NULL (the system's) when it cannot tell. */
static const char *guess_lang(const char *text)
{
    static const struct {
        const char *lang;
        const char *w[8];
    } W[] = {
        { "es", { " que ", " el ", " la ", " los ", " es ", " por ", " una ", " con " } },
        { "en", { " the ", " and ", " is ", " of ", " to ", " you ", " it ", " that " } },
        { "de", { " der ", " die ", " und ", " ist ", " das ", " nicht ", " ich ", " mit " } },
        { "fr", { " le ", " les ", " est ", " et ", " des ", " une ", " pas ", " vous " } },
        { "it", { " il ", " che ", " di ", " non ", " una ", " per ", " sono ", " gli " } },
    };
    char buf[1600];
    int n = 1;
    buf[0] = ' ';
    for (const char *p = text; *p && n < (int)sizeof buf - 2; p++) {
        char ch = *p;
        if (ch >= 'A' && ch <= 'Z') ch += 32;
        if (ch == '\n' || ch == ',' || ch == '.' || ch == ':' || ch == ';') ch = ' ';
        buf[n++] = ch;
    }
    buf[n++] = ' ';
    buf[n] = 0;
    int best = -1, score = 0;
    for (int i = 0; i < (int)(sizeof W / sizeof W[0]); i++) {
        if (!aos_hal_say_has(W[i].lang)) continue;
        int sc = 0;
        for (int k = 0; k < 8; k++)
            for (const char *p = buf; (p = strstr(p, W[i].w[k])); p++) sc++;
        if (i == 0 && (strstr(text, "ñ") || strstr(text, "¿") || strstr(text, "¡"))) sc += 3;
        if (sc > score) {
            score = sc;
            best = i;
        }
    }
    return best >= 0 ? W[best].lang : NULL;
}

void ch_say(ch_t *c, int msg)
{
    if (msg < 0 || msg >= c->nmsg) return;
    bool again = c->speaking == msg && aos_hal_say_busy();
    aos_hal_say_stop();
    c->speaking = -1;
    if (again) return;                                  /* a second tap stops it */
    if (!aos_hal_say_lang(c->msgs[msg].text, guess_lang(c->msgs[msg].text))) {
        aos_ui_toast(_("No hay voces en la tarjeta (carpeta tts)"), 2000);
        return;
    }
    c->speaking = msg;
}

/* -------------------------------------------------------------------------- */
/* Sending and receiving                                                       */

static void commit_answer(ch_t *c, bool stopped)
{
    ch_req_t *r = &c->rq;
    if (c->live_lbl) {
        lv_obj_delete(lv_obj_get_parent(lv_obj_get_parent(c->live_lbl)));
        c->live_lbl = NULL;
    }
    if (r->olen) {
        if (stopped || r->note[0]) {
            char note[140];
            snprintf(note, sizeof note, "\n\n%s", stopped ? _("(cortado)") : r->note);
            int nl = (int)strlen(note);
            char *t = malloc(r->olen + nl + 1);
            if (t) {
                memcpy(t, r->out, r->olen);
                memcpy(t + r->olen, note, nl + 1);
                ch_chat_add(c, 'a', t, r->olen + nl);
                free(t);
            }
        } else {
            ch_chat_add(c, 'a', r->out, r->olen);
        }
        ch_view_add(c, 'a', c->msgs[c->nmsg - 1].text);
        if ((c->voice || c->voice_once) && !stopped) ch_say(c, c->nmsg - 1);
    }
    c->voice_once = false;
    if (r->err[0]) ch_view_error(c, r->err);
    ch_chat_save(c);
    free(r->line);
    free(r->out);
    memset(r, 0, sizeof *r);
    send_refresh(c);
    bar_refresh(c);
    ch_view_bottom(c);
}

static void send_now(ch_t *c)
{
    if (c->rq.id) return;
    const char *txt = lv_textarea_get_text(c->ta);
    while (*txt == ' ' || *txt == '\n') txt++;
    if (!*txt) return;
    if (!ch_svc_by_id(c, c->active)) {
        aos_ui_toast(_("Primero elegí un servicio en Ajustes."), 2000);
        open_settings(c);
        return;
    }
    bool first = c->nmsg == 0;
    if (c->speaking >= 0) {
        aos_hal_say_stop();
        c->speaking = -1;
    }
    ch_chat_add(c, 'u', txt, -1);
    lv_textarea_set_text(c->ta, "");
    if (first) lv_obj_clean(c->list);                   /* the empty-chat hint goes */
    ch_view_add(c, 'u', c->msgs[c->nmsg - 1].text);
    bar_refresh(c);
    if (!ch_net_send(c)) {
        ch_view_error(c, c->rq.err);
        c->rq.err[0] = 0;
        ch_chat_save(c);
    } else {
        ch_view_live(c, NULL);
    }
    send_refresh(c);
    ch_view_bottom(c);
}

void ch_send_text(ch_t *c, const char *text)
{
    lv_textarea_set_text(c->ta, text);
    send_now(c);
}

void ch_voice_ui(ch_t *c)
{
    if (!c->mic_btn) return;
    lv_color_t bg = c->vphase == 1 ? AOS_C_RED : c->vphase == 2 ? AOS_C_ORANGE : AOS_C_CARD2;
    lv_obj_set_style_bg_color(c->mic_btn, bg, 0);
    lv_label_set_text(c->mic_lbl, c->vphase == 1 ? LV_SYMBOL_STOP : c->vphase == 2 ? LV_SYMBOL_REFRESH : AOS_SYM_MICROPHONE);
    lv_obj_set_style_text_font(c->mic_lbl, c->vphase ? aos_font_body : &aos_sym_44, 0);   /* the mic is a system glyph */
    lv_textarea_set_placeholder_text(c->ta, c->vphase == 1   ? _("Escuchando… (tocá para terminar)")
                                            : c->vphase == 2 ? _("Pasando la voz a texto…")
                                                             : _("Escribí un mensaje"));
}

static void mic_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    if (c->kb && !lv_obj_has_flag(c->kb, LV_OBJ_FLAG_HIDDEN)) kb_hide(c);
    ch_voice_toggle(c);
}

static void send_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    if (c->rq.id) {
        ch_net_stop(c, true);
        commit_answer(c, true);
        return;
    }
    send_now(c);
}

static void timer_cb(lv_timer_t *t)
{
    ch_t *c = lv_timer_get_user_data(t);
    static uint32_t last_key;
    if (lv_tick_get() - last_key > 1000) {
        last_key = lv_tick_get();
        if (ch_key_import(c)) {
            aos_ui_toast(_("Clave cargada desde el portal"), 1500);
            if (c->panel && c->edit_idx >= 0) open_service(c, c->edit_idx);
        }
        uint32_t m = ch_files_mtime();
        if (m != c->files_mtime && !c->panel) {        /* the portal changed them */
            c->files_mtime = m;
            ch_svc_load(c);
            ch_settings_load(c);
            if (!ch_svc_by_id(c, c->active) && c->nsvc) c->active = c->svc[0].id;
            bar_refresh(c);
            if (!c->nmsg) ch_view_rebuild(c);
        }
    }
    if (c->models_req) {
        aos_http_state_t st = aos_hal_http_state(c->models_req);
        if (st != AOS_HTTP_BUSY) {
            ch_models_done(c, st == AOS_HTTP_DONE);
        }
    }
    ch_voice_tick(c);
    if (!c->rq.id) return;
    int before = c->rq.olen;
    bool going = ch_net_poll(c);
    if (going) {
        if (c->rq.olen != before) {
            bool at_end = lv_obj_get_scroll_bottom(c->list) < 80;
            ch_view_live(c, c->rq.out);
            if (at_end) ch_view_bottom(c);
        }
        return;
    }
    commit_answer(c, false);
}

/* -------------------------------------------------------------------------- */
/* Sheets                                                                      */

static lv_obj_t *panel_open(ch_t *c, const char *title)
{
    panel_close(c);
    kb_hide(c);
    lv_obj_t *p = lv_obj_create(c->root);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(p, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    c->panel = p;

    lv_obj_t *head = lv_obj_create(p);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, LV_PCT(100), 96);
    lv_obj_set_style_pad_hor(head, 12, 0);
    lv_obj_t *back = icon_btn(head, LV_SYMBOL_LEFT, (lv_event_cb_t)NULL, NULL);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *t = lv_label_create(head);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, aos_font_body, 0);
    lv_obj_set_style_text_color(t, AOS_C_TEXT, 0);
    lv_obj_center(t);

    lv_obj_t *sc = lv_obj_create(p);
    lv_obj_remove_style_all(sc);
    lv_obj_set_width(sc, LV_PCT(100));
    lv_obj_set_flex_grow(sc, 1);
    lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(sc, 24, 0);
    lv_obj_set_style_pad_bottom(sc, 24, 0);
    lv_obj_set_style_pad_row(sc, 8, 0);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    c->panel_scroll = sc;
    if (c->kb) lv_obj_move_foreground(c->kb);
    return back;
}

static void panel_close(ch_t *c)
{
    if (!c->panel) return;
    kb_hide(c);
    if (c->models_req) {
        aos_hal_http_release(c->models_req);
        c->models_req = 0;
    }
    lv_obj_delete(c->panel);
    c->panel = c->panel_scroll = NULL;
    c->files_mtime = ch_files_mtime();                  /* what the sheets saved is not news */
    c->edit_idx = -1;
    c->ed_name = c->ed_kind = c->ed_url = c->ed_key = c->ed_model = c->ed_models = c->sys_ta = NULL;
    c->stt_dd = c->stt_ta = NULL;
    c->del_armed = 0;
}

static lv_obj_t *list_row(lv_obj_t *parent, const char *title, const char *sub, bool on)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(r, on ? AOS_C_CARD2 : AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, 16, 0);
    lv_obj_set_style_pad_all(r, 18, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(r, 4, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = lv_label_create(r);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(t, aos_font_small, 0);
    lv_obj_set_style_text_color(t, on ? AOS_C_ACCENT : AOS_C_TEXT, 0);
    ch_set_label(t, title);
    if (sub && sub[0]) {
        lv_obj_t *s = lv_label_create(r);
        lv_obj_set_width(s, LV_PCT(100));
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(s, aos_font_caption, 0);
        lv_obj_set_style_text_color(s, AOS_C_DIM, 0);
        lv_label_set_text(s, sub);
    }
    return r;
}

/* ---- conversations ---- */

#define MAX_CHATS 120

static void chats_open(ch_t *c);

static void chat_pick_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (c->rq.id) {
        aos_ui_toast(_("Esperá a que termine la respuesta."), 1500);
        return;
    }
    ch_chat_load(c, id);
    panel_close(c);
    ch_view_rebuild(c);
    bar_refresh(c);
}

static void chat_del_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    int id = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (c->del_armed != id || lv_tick_get() - c->del_t > 3000) {
        c->del_armed = id;
        c->del_t = lv_tick_get();
        aos_ui_toast(_("Tocá de nuevo para borrarla"), 1500);
        return;
    }
    ch_chat_delete(id);
    if (id == c->chat_id && !c->rq.id) {
        ch_chat_clear(c);
        ch_view_rebuild(c);
        bar_refresh(c);
    }
    chats_open(c);
}

static void panel_back_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    if (c->edit_idx >= 0 || c->ed_models) {
        if (!svc_from_fields(c)) return;
        open_settings(c);
        return;
    }
    if (c->sys_ta) {
        snprintf(c->system, sizeof c->system, "%s", lv_textarea_get_text(c->sys_ta));
        if (c->stt_ta) snprintf(c->stt_model, sizeof c->stt_model, "%s", lv_textarea_get_text(c->stt_ta));
        ch_settings_save(c);
    }
    panel_close(c);
    ch_view_rebuild(c);
    bar_refresh(c);
}

static void chats_open(ch_t *c)
{
    lv_obj_t *back = panel_open(c, _("Conversaciones"));
    lv_obj_add_event_cb(back, panel_back_cb, LV_EVENT_CLICKED, c);
    int *ids = malloc(MAX_CHATS * sizeof(int));
    char (*titles)[64] = malloc(MAX_CHATS * 64);
    uint32_t *times = malloc(MAX_CHATS * sizeof(uint32_t));
    int n = ids && titles && times ? ch_chat_list(ids, titles, times, MAX_CHATS) : 0;
    if (!n) caption(c->panel_scroll, _("Todavía no hay conversaciones guardadas."));
    for (int i = 0; i < n; i++) {
        char when[40] = "";
        if (times[i] > 1600000000u) {
            time_t tt = (time_t)times[i];
            struct tm tm;
            localtime_r(&tt, &tm);
            snprintf(when, sizeof when, "%02d/%02d %02d:%02d", tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min);
        }
        lv_obj_t *row = lv_obj_create(c->panel_scroll);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 8, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *r = list_row(row, titles[i][0] ? titles[i] : _("(sin título)"), when, ids[i] == c->chat_id);
        lv_obj_set_flex_grow(r, 1);
        lv_obj_set_width(r, 1);
        lv_obj_set_user_data(r, (void *)(intptr_t)ids[i]);
        lv_obj_add_event_cb(r, chat_pick_cb, LV_EVENT_CLICKED, c);
        lv_obj_t *d = icon_btn(row, LV_SYMBOL_TRASH, chat_del_cb, c);
        lv_obj_set_user_data(d, (void *)(intptr_t)ids[i]);
    }
    free(ids);
    free(titles);
    free(times);
}

static void menu_cb(lv_event_t *e)
{
    chats_open(lv_event_get_user_data(e));
}

static void new_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    if (c->rq.id) {
        ch_net_stop(c, true);
        commit_answer(c, true);
    }
    if (c->speaking >= 0) aos_hal_say_stop();
    c->speaking = -1;
    ch_chat_clear(c);
    ch_view_rebuild(c);
    bar_refresh(c);
}

/* ---- settings ---- */

static void svc_pick_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    int idx = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    open_service(c, idx);
}

static void preset_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    int p = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (c->nsvc >= CH_MAX_SVC) return;
    int id = 1;
    for (int i = 0; i < c->nsvc; i++)
        if (c->svc[i].id >= id) id = c->svc[i].id + 1;
    ch_svc_t *s = &c->svc[c->nsvc++];
    memset(s, 0, sizeof *s);
    s->id = id;
    s->kind = PRESETS[p].kind;
    snprintf(s->name, sizeof s->name, "%s", p == N_PRESETS - 1 ? _("Mi servidor") : PRESETS[p].name);
    snprintf(s->url, sizeof s->url, "%s", PRESETS[p].url);
    snprintf(s->model, sizeof s->model, "%s", PRESETS[p].model);
    ch_key_set(id, NULL);                               /* a stale key of a deleted service with this id */
    ch_svc_save(c);
    if (!c->active) {
        c->active = id;
        ch_settings_save(c);
    }
    open_service(c, c->nsvc - 1);
}

static void add_svc_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    if (c->sys_ta) {
        snprintf(c->system, sizeof c->system, "%s", lv_textarea_get_text(c->sys_ta));
        if (c->stt_ta) snprintf(c->stt_model, sizeof c->stt_model, "%s", lv_textarea_get_text(c->stt_ta));
        ch_settings_save(c);
    }
    lv_obj_t *back = panel_open(c, _("Agregar servicio"));
    c->edit_idx = c->nsvc;                              /* "back" goes to the settings */
    lv_obj_add_event_cb(back, panel_back_cb, LV_EVENT_CLICKED, c);
    caption(c->panel_scroll, _("Cada servicio pide su clave, que se saca en su página para desarrolladores. "
                               "Ollama y LM Studio corren en una computadora de tu red y no piden clave."));
    for (int i = 0; i < N_PRESETS; i++) {
        lv_obj_t *r = list_row(c->panel_scroll, _(PRESETS[i].name), PRESETS[i].url, false);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r, preset_cb, LV_EVENT_CLICKED, c);
    }
}

/* the service of the k-th entry of the speech-to-text list (0 none) */
static int stt_id_at(ch_t *c, int k)
{
    for (int i = 0; i < c->nsvc; i++)
        if (c->svc[i].kind == CH_KIND_OPENAI && --k == 0) return c->svc[i].id;
    return 0;
}

static void stt_dd_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    c->stt = stt_id_at(c, (int)lv_dropdown_get_selected(c->stt_dd));
    ch_svc_t *s = ch_svc_by_id(c, c->stt);
    if (s) {
        snprintf(c->stt_model, sizeof c->stt_model, "%s", ch_voice_default_model(s));
        lv_textarea_set_text(c->stt_ta, c->stt_model);
    }
    ch_settings_save(c);
}

static void voice_sw_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    c->voice = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    ch_settings_save(c);
}

static void open_settings(ch_t *c)
{
    lv_obj_t *back = panel_open(c, _("Ajustes"));
    lv_obj_add_event_cb(back, panel_back_cb, LV_EVENT_CLICKED, c);
    caption(c->panel_scroll, _("Servicios: tocá uno para usarlo o cambiarlo"));
    for (int i = 0; i < c->nsvc; i++) {
        char sub[300], key[8];
        bool has = ch_key_get(c->svc[i].id, key, sizeof key);
        snprintf(sub, sizeof sub, "%s · %s%s", c->svc[i].model[0] ? c->svc[i].model : _("sin modelo"),
                 c->svc[i].kind == CH_KIND_ANTHROPIC ? "Anthropic" : "OpenAI",
                 has ? "" : _(" · sin clave"));
        lv_obj_t *r = list_row(c->panel_scroll, c->svc[i].name, sub, c->svc[i].id == c->active);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r, svc_pick_cb, LV_EVENT_CLICKED, c);
    }
    lv_obj_t *add = pill_btn(c->panel_scroll, LV_SYMBOL_PLUS "  " "", AOS_C_CARD2, add_svc_cb, c);
    lv_label_set_text(lv_obj_get_child(add, 0), _("Agregar servicio"));
    lv_obj_t *vr = lv_obj_create(c->panel_scroll);
    lv_obj_remove_style_all(vr);
    lv_obj_set_size(vr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(vr, 14, 0);
    lv_obj_set_flex_flow(vr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *vl = lv_label_create(vr);
    lv_obj_set_flex_grow(vl, 1);
    lv_label_set_long_mode(vl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(vl, aos_font_small, 0);
    lv_obj_set_style_text_color(vl, AOS_C_TEXT, 0);
    lv_label_set_text(vl, _("Leer las respuestas en voz alta"));
    lv_obj_t *sw = lv_switch_create(vr);
    if (c->voice) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, voice_sw_cb, LV_EVENT_VALUE_CHANGED, c);
    caption(c->panel_scroll, aos_hal_say_has(NULL) || aos_hal_say_has("es") || aos_hal_say_has("en")
                                 ? _("Tocar una respuesta también la lee; otro toque la corta.")
                                 : _("Faltan las voces en la tarjeta (carpeta tts)."));
    caption(c->panel_scroll, _("Voz a texto (el botón del micrófono)"));
    c->stt_dd = lv_dropdown_create(c->panel_scroll);
    lv_obj_set_width(c->stt_dd, LV_PCT(100));
    lv_obj_set_style_text_font(c->stt_dd, aos_font_small, 0);
    lv_obj_set_style_bg_color(c->stt_dd, AOS_C_CARD, 0);
    lv_obj_set_style_text_color(c->stt_dd, AOS_C_TEXT, 0);
    lv_obj_set_style_border_width(c->stt_dd, 0, 0);
    lv_obj_set_style_radius(c->stt_dd, 14, 0);
    lv_obj_t *sdl = lv_dropdown_get_list(c->stt_dd);
    lv_obj_set_style_bg_color(sdl, AOS_C_CARD2, 0);
    lv_obj_set_style_text_color(sdl, AOS_C_TEXT, 0);
    lv_obj_set_style_text_font(sdl, aos_font_small, 0);
    lv_dropdown_set_options(c->stt_dd, _("Ninguno"));
    int sel = 0, k = 0;
    for (int i = 0; i < c->nsvc; i++) {
        if (c->svc[i].kind != CH_KIND_OPENAI) continue;   /* Anthropic has no speech to text */
        lv_dropdown_add_option(c->stt_dd, c->svc[i].name, LV_DROPDOWN_POS_LAST);
        k++;
        if (c->svc[i].id == c->stt) sel = k;
    }
    lv_dropdown_set_selected(c->stt_dd, sel);
    lv_obj_add_event_cb(c->stt_dd, stt_dd_cb, LV_EVENT_VALUE_CHANGED, c);
    c->stt_ta = field(c, c->panel_scroll, _("Modelo de voz a texto"), c->stt_model, "whisper-1", true);
    caption(c->panel_scroll, _("Sirve un servicio con la API de OpenAI que tenga voz a texto: OpenAI, Groq, o un "
                               "servidor whisper en tu red."));
    c->sys_ta = field(c, c->panel_scroll, _("Instrucciones para el modelo (opcional)"), c->system,
                      _("Por ejemplo: contestá corto y en castellano rioplatense."), false);
    caption(c->panel_scroll, _("Las claves se guardan en la placa, no en la tarjeta. También se cargan desde la "
                               "página Charla del portal."));
}

/* ---- one service ---- */

void ch_models_done(ch_t *c, bool ok)
{
    int id = c->models_req;
    c->models_req = 0;
    if (!c->ed_models) {
        aos_hal_http_release(id);
        return;
    }
    lv_obj_clean(c->ed_models);
    const char *body = aos_hal_http_body(id);
    if (!ok || !body) {
        int st = aos_hal_http_status(id);
        char msg[240];
        if (st >= 400) snprintf(msg, sizeof msg, _("El servicio contestó %d."), st);
        else snprintf(msg, sizeof msg, "%s", ch_net_err_text(st));
        if (body) {
            const char *end = body + aos_hal_http_len(id);
            char m[160];
            if (ch_json_str(ch_json_key(body, end, "message"), end, m, sizeof m) > 0)
                snprintf(msg + strlen(msg), sizeof msg - strlen(msg), " %s", m);
        }
        lv_obj_t *l = caption(c->ed_models, msg);
        lv_obj_set_style_text_color(l, AOS_C_RED, 0);
        aos_hal_http_release(id);
        return;
    }
    char (*ids)[120] = malloc(300 * 120);
    int n = ids ? ch_models_parse(body, ids, 300) : 0;
    aos_hal_http_release(id);
    if (!n) caption(c->ed_models, _("El servicio no devolvió modelos."));
    for (int i = 0; i < n; i++) {
        lv_obj_t *r = list_row(c->ed_models, ids[i], NULL, false);
        lv_obj_set_style_pad_all(r, 12, 0);
        lv_obj_add_event_cb(r, ch_model_pick_cb, LV_EVENT_CLICKED, c);
    }
    free(ids);
}

void ch_model_pick_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    lv_obj_t *r = lv_event_get_current_target(e);
    if (c->ed_model) {
        lv_textarea_set_text(c->ed_model, lv_label_get_text(lv_obj_get_child(r, 0)));
        lv_obj_scroll_to_view_recursive(c->ed_model, LV_ANIM_ON);
    }
}

/* the fields into the service; false if the address is no good */
static bool svc_from_fields(ch_t *c)
{
    if (c->edit_idx < 0 || c->edit_idx >= c->nsvc || !c->ed_name) return true;
    ch_svc_t *s = &c->svc[c->edit_idx];
    const char *url = lv_textarea_get_text(c->ed_url);
    if (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)) {
        aos_ui_toast(_("La dirección empieza con http:// o https://"), 2000);
        return false;
    }
    snprintf(s->name, sizeof s->name, "%s", lv_textarea_get_text(c->ed_name));
    for (char *p = s->name; *p; p++)
        if (*p == '|') *p = '/';
    if (!s->name[0]) snprintf(s->name, sizeof s->name, "%s", _("Servicio"));
    snprintf(s->url, sizeof s->url, "%s", url);
    size_t ul = strlen(s->url);
    while (ul && s->url[ul - 1] == '/') s->url[--ul] = 0;
    snprintf(s->model, sizeof s->model, "%s", lv_textarea_get_text(c->ed_model));
    for (char *p = s->model; *p; p++)
        if (*p == '|' || *p == ' ') *p = '-';
    s->kind = lv_dropdown_get_selected(c->ed_kind) == 1 ? CH_KIND_ANTHROPIC : CH_KIND_OPENAI;
    const char *k = lv_textarea_get_text(c->ed_key);
    if (k[0]) ch_key_set(s->id, k);
    lv_textarea_set_text(c->ed_key, "");
    ch_svc_save(c);
    return true;
}

static void use_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    if (!svc_from_fields(c)) return;
    c->active = c->svc[c->edit_idx].id;
    ch_settings_save(c);
    panel_close(c);
    ch_view_rebuild(c);
    bar_refresh(c);
}

static void models_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    if (c->models_req || !svc_from_fields(c)) return;
    c->models_req = ch_models_start(c, &c->svc[c->edit_idx]);
    lv_obj_clean(c->ed_models);
    caption(c->ed_models, c->models_req > 0 ? _("Pidiendo la lista…") : _("No pude pedir la lista."));
    if (c->models_req <= 0) c->models_req = 0;
}

static void del_svc_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    if (c->del_armed != -2 || lv_tick_get() - c->del_t > 3000) {
        c->del_armed = -2;
        c->del_t = lv_tick_get();
        aos_ui_toast(_("Tocá de nuevo para borrar el servicio y su clave"), 1800);
        return;
    }
    int i = c->edit_idx;
    ch_key_set(c->svc[i].id, NULL);
    if (c->active == c->svc[i].id) c->active = 0;
    memmove(&c->svc[i], &c->svc[i + 1], (c->nsvc - i - 1) * sizeof c->svc[0]);
    c->nsvc--;
    if (!c->active && c->nsvc) c->active = c->svc[0].id;
    ch_svc_save(c);
    ch_settings_save(c);
    c->edit_idx = -1;
    open_settings(c);
}

static void field_save_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    svc_from_fields(c);
}

static void open_service(ch_t *c, int idx)
{
    if (idx < 0 || idx >= c->nsvc) return;
    ch_svc_t *s = &c->svc[idx];
    if (c->sys_ta) {
        snprintf(c->system, sizeof c->system, "%s", lv_textarea_get_text(c->sys_ta));
        if (c->stt_ta) snprintf(c->stt_model, sizeof c->stt_model, "%s", lv_textarea_get_text(c->stt_ta));
        ch_settings_save(c);
    }
    lv_obj_t *back = panel_open(c, s->name);
    c->edit_idx = idx;
    lv_obj_add_event_cb(back, panel_back_cb, LV_EVENT_CLICKED, c);
    lv_obj_t *sc = c->panel_scroll;
    lv_obj_t *use = pill_btn(sc, _("Usar este servicio"), AOS_C_ACCENT, use_cb, c);
    lv_obj_set_width(use, LV_PCT(100));
    c->ed_name = field(c, sc, _("Nombre"), s->name, NULL, true);
    caption(sc, _("Protocolo"));
    c->ed_kind = lv_dropdown_create(sc);
    lv_obj_set_width(c->ed_kind, LV_PCT(100));
    lv_dropdown_set_options(c->ed_kind, "OpenAI\nAnthropic");
    lv_dropdown_set_selected(c->ed_kind, s->kind == CH_KIND_ANTHROPIC ? 1 : 0);
    lv_obj_set_style_text_font(c->ed_kind, aos_font_small, 0);
    lv_obj_set_style_bg_color(c->ed_kind, AOS_C_CARD, 0);
    lv_obj_set_style_text_color(c->ed_kind, AOS_C_TEXT, 0);
    lv_obj_set_style_border_width(c->ed_kind, 0, 0);
    lv_obj_set_style_radius(c->ed_kind, 14, 0);
    lv_obj_t *dl = lv_dropdown_get_list(c->ed_kind);
    lv_obj_set_style_bg_color(dl, AOS_C_CARD2, 0);
    lv_obj_set_style_text_color(dl, AOS_C_TEXT, 0);
    lv_obj_set_style_text_font(dl, aos_font_small, 0);
    lv_obj_set_style_border_width(dl, 0, 0);
    lv_obj_add_event_cb(c->ed_kind, field_save_cb, LV_EVENT_VALUE_CHANGED, c);
    c->ed_url = field(c, sc, _("Dirección"), s->url, "https://…/v1", true);
    char key[8];
    bool has = ch_key_get(s->id, key, sizeof key);
    c->ed_key = field(c, sc, _("Clave"), "", has ? _("cargada (escribí otra para cambiarla)") : _("sin clave"), true);
    lv_textarea_set_password_mode(c->ed_key, true);
    c->ed_model = field(c, sc, _("Modelo"), s->model, _("el nombre exacto del modelo"), true);
    lv_obj_t *mb = pill_btn(sc, _("Ver los modelos del servicio"), AOS_C_CARD2, models_cb, c);
    lv_obj_set_width(mb, LV_PCT(100));
    c->ed_models = lv_obj_create(sc);
    lv_obj_remove_style_all(c->ed_models);
    lv_obj_set_size(c->ed_models, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c->ed_models, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c->ed_models, 6, 0);
    lv_obj_t *del = pill_btn(sc, _("Borrar el servicio"), AOS_C_CARD, del_svc_cb, c);
    lv_obj_set_width(del, LV_PCT(100));
    lv_obj_set_style_text_color(lv_obj_get_child(del, 0), AOS_C_RED, 0);
}

static void cfg_cb(lv_event_t *e)
{
    open_settings(lv_event_get_user_data(e));
}

/* -------------------------------------------------------------------------- */
/* The screen                                                                  */

static void build_ui(ch_t *c)
{
    lv_obj_t *root = c->root;
    lv_obj_set_style_bg_color(root, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    c->col = lv_obj_create(root);
    lv_obj_remove_style_all(c->col);
    lv_obj_set_size(c->col, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(c->col, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c->col, LV_OBJ_FLAG_SCROLLABLE);

    /* the bar */
    c->bar = lv_obj_create(c->col);
    lv_obj_remove_style_all(c->bar);
    lv_obj_set_size(c->bar, LV_PCT(100), 100);
    lv_obj_set_style_pad_hor(c->bar, 8, 0);
    lv_obj_set_flex_flow(c->bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c->bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_border_side(c->bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(c->bar, 1, 0);
    lv_obj_set_style_border_color(c->bar, AOS_C_CARD2, 0);
    icon_btn(c->bar, LV_SYMBOL_LIST, menu_cb, c);
    lv_obj_t *mid = lv_obj_create(c->bar);
    lv_obj_remove_style_all(mid);
    lv_obj_set_height(mid, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(mid, 1);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(mid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mid, cfg_cb, LV_EVENT_CLICKED, c);
    c->title_lbl = lv_label_create(mid);
    lv_obj_set_width(c->title_lbl, LV_PCT(100));
    lv_label_set_long_mode(c->title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(c->title_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(c->title_lbl, aos_font_small, 0);
    lv_obj_set_style_text_color(c->title_lbl, AOS_C_TEXT, 0);
    lv_obj_set_height(c->title_lbl, lv_font_get_line_height(aos_font_small));
    c->sub_lbl = lv_label_create(mid);
    lv_obj_set_width(c->sub_lbl, LV_PCT(100));
    lv_label_set_long_mode(c->sub_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(c->sub_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(c->sub_lbl, aos_font_tiny, 0);
    lv_obj_set_style_text_color(c->sub_lbl, AOS_C_DIM, 0);
    icon_btn(c->bar, LV_SYMBOL_PLUS, new_cb, c);
    icon_btn(c->bar, LV_SYMBOL_SETTINGS, cfg_cb, c);

    /* the conversation */
    c->list = lv_obj_create(c->col);
    lv_obj_remove_style_all(c->list);
    lv_obj_set_width(c->list, LV_PCT(100));
    lv_obj_set_flex_grow(c->list, 1);
    lv_obj_set_flex_flow(c->list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(c->list, 16, 0);
    lv_obj_set_style_pad_row(c->list, 14, 0);
    lv_obj_add_flag(c->list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(c->list, LV_DIR_VER);

    /* what is typed */
    c->inbar = lv_obj_create(c->col);
    lv_obj_remove_style_all(c->inbar);
    lv_obj_set_size(c->inbar, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c->inbar, 12, 0);
    lv_obj_set_style_pad_column(c->inbar, 10, 0);
    lv_obj_set_flex_flow(c->inbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c->inbar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    c->ta = lv_textarea_create(c->inbar);
    lv_obj_set_flex_grow(c->ta, 1);
    lv_obj_set_height(c->ta, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(c->ta, 220, 0);
    lv_obj_set_style_text_font(c->ta, aos_font_small, 0);
    lv_obj_set_style_bg_color(c->ta, AOS_C_CARD, 0);
    lv_obj_set_style_text_color(c->ta, AOS_C_TEXT, 0);
    lv_obj_set_style_border_width(c->ta, 0, 0);
    lv_obj_set_style_radius(c->ta, 28, 0);
    lv_obj_set_style_pad_hor(c->ta, 20, 0);
    lv_obj_set_style_pad_ver(c->ta, 14, 0);
    lv_textarea_set_placeholder_text(c->ta, _("Escribí un mensaje"));
    lv_obj_add_event_cb(c->ta, ta_focus_cb, LV_EVENT_CLICKED, c);
    c->mic_btn = lv_button_create(c->inbar);
    lv_obj_remove_style_all(c->mic_btn);
    lv_obj_set_size(c->mic_btn, 72, 72);
    lv_obj_set_style_radius(c->mic_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(c->mic_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(c->mic_btn, LV_OPA_70, LV_STATE_PRESSED);
    c->mic_lbl = lv_label_create(c->mic_btn);
    lv_obj_set_style_text_color(c->mic_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(c->mic_lbl, aos_font_body, 0);
    lv_obj_center(c->mic_lbl);
    lv_obj_add_event_cb(c->mic_btn, mic_cb, LV_EVENT_CLICKED, c);
    c->send_btn = lv_button_create(c->inbar);
    lv_obj_remove_style_all(c->send_btn);
    lv_obj_set_size(c->send_btn, 72, 72);
    lv_obj_set_style_radius(c->send_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(c->send_btn, AOS_C_ACCENT, 0);
    lv_obj_set_style_bg_opa(c->send_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(c->send_btn, LV_OPA_70, LV_STATE_PRESSED);
    c->send_lbl = lv_label_create(c->send_btn);
    lv_obj_set_style_text_color(c->send_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(c->send_lbl, aos_font_body, 0);
    lv_obj_center(c->send_lbl);
    lv_obj_add_event_cb(c->send_btn, send_cb, LV_EVENT_CLICKED, c);

    /* the keyboard, over everything, hidden */
    c->kb = lv_keyboard_create(root);
    lv_obj_set_size(c->kb, LV_PCT(100), lv_obj_get_height(root) > lv_obj_get_width(root) ? 440 : 300);
    lv_obj_align(c->kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_flag(c->kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(c->kb, kb_event_cb, LV_EVENT_READY, c);
    lv_obj_add_event_cb(c->kb, kb_event_cb, LV_EVENT_CANCEL, c);

    lv_obj_update_layout(root);
    ch_voice_ui(c);
    send_refresh(c);
    bar_refresh(c);
    ch_view_rebuild(c);
    if (c->rq.id) ch_view_live(c, c->rq.out);
}

static void *ch_create(aos_app_t *self, lv_obj_t *root)
{
    ch_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->self = self;
    c->root = root;
    c->edit_idx = -1;
    c->speaking = -1;
    ch_data_dirs();
    ch_svc_load(c);
    ch_settings_load(c);
    if (!ch_svc_by_id(c, c->active) && c->nsvc) c->active = c->svc[0].id;
    ch_key_import(c);
    c->files_mtime = ch_files_mtime();
    build_ui(c);
    c->timer = lv_timer_create(timer_cb, 80, c);
    return c;
}

static void ch_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    ch_t *c = inst;
    if (!c) return;
    if (c->timer) lv_timer_delete(c->timer);
    if (c->speaking >= 0) aos_hal_say_stop();
    ch_voice_end(c);
    if (c->rq.id) {
        ch_net_stop(c, true);
        if (c->rq.olen) {                                  /* what came so far is kept */
            ch_chat_add(c, 'a', c->rq.out, c->rq.olen);
            ch_chat_save(c);
        }
    }
    free(c->rq.line);
    free(c->rq.out);
    if (c->models_req) aos_hal_http_release(c->models_req);
    ch_chat_clear(c);
    free(c->msgs);
    free(c);
}

static bool ch_back(aos_app_t *self, void *inst)
{
    (void)self;
    ch_t *c = inst;
    if (c->kb && !lv_obj_has_flag(c->kb, LV_OBJ_FLAG_HIDDEN)) {
        kb_hide(c);
        return true;
    }
    if (c->panel) {
        if (c->edit_idx >= 0) {
            if (svc_from_fields(c)) open_settings(c);
            return true;
        }
        if (c->sys_ta) {
            snprintf(c->system, sizeof c->system, "%s", lv_textarea_get_text(c->sys_ta));
            ch_settings_save(c);
        }
        panel_close(c);
        ch_view_rebuild(c);
        bar_refresh(c);
        return true;
    }
    return false;
}

static bool ch_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    ch_t *c = inst;
    bool panel = c->panel != NULL;
    c->panel = c->panel_scroll = NULL;
    c->live_lbl = NULL;
    c->mic_btn = c->mic_lbl = NULL;
    c->edit_idx = -1;
    c->ed_name = c->ed_kind = c->ed_url = c->ed_key = c->ed_model = c->ed_models = c->sys_ta = NULL;
    lv_obj_clean(root);
    c->root = root;
    build_ui(c);
    if (panel) open_settings(c);
    return true;
}

static bool ch_init(aos_app_t *app)
{
    app->desc.id       = "aos.charla";
    app->desc.name     = "Charla";
    app->desc.icon     = LV_SYMBOL_EDIT;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x7D5BF6;
    app->desc.color_b  = 0x3A1F9E;
    app->desc.order    = 200;
    aos_icon_set_ops(app, CH_ICON, sizeof CH_ICON);
    app->create  = ch_create;
    app->destroy = ch_destroy;
    app->back    = ch_back;
    app->resize  = ch_resize;
    return true;
}

AOS_APP_ENTRY(ch_init);
