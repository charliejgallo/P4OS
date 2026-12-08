/*
 * P4OS - Vision, the engine: esp-dl's detectors behind the plain C table of
 * main/ve_api.h.
 *
 * Each kind is one or two dl::Model over the app's buffers (the .espdl files
 * of a pack), with esp-dl's own pre- and post-processing set up as its model
 * components do it (esp-dl/models/<model>/<model>.cpp, MIT): the same means
 * and scales, letterbox, anchors and thresholds. The models' feature maps go
 * to PSRAM (no internal RAM is asked for: internal_size 0).
 *
 * Text (VE_K_TEXT) is esp-dl's PP-OCRv6 (models/pp_ocr_v6, MIT): its own
 * letterbox, detection post-processing, rotated crops and CTC decoding
 * (engine/ocr/), with the two models set up here as pp_ocr_v6.cpp's Det and
 * Rec do. Those helpers take RGB888, so the frame is converted first.
 *
 * The image comes as the app decoded it, RGB565 in LVGL's byte order; esp-dl
 * wants it without padding at the end of the rows, so a padded frame is
 * packed into a buffer of the engine's first.
 */
#include "ve_api.h"

#include "dl_cls_postprocessor.hpp"
#include "dl_detect_espdet_postprocessor.hpp"
#include "dl_detect_mnp_postprocessor.hpp"
#include "dl_detect_msr_postprocessor.hpp"
#include "dl_detect_pico_postprocessor.hpp"
#include "dl_detect_yolo11_postprocessor.hpp"
#include "dl_image_preprocessor.hpp"
#include "dl_model_base.hpp"
#include "fbs_model.hpp"
#include "hand_gesture_cls_postprocessor.hpp"
#include "pp_ocr_v6_det_postprocessor.hpp"
#include "pp_ocr_v6_image_preprocessor.hpp"
#include "pp_ocr_v6_rec_postprocessor.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include <limits>
#include <stdio.h>
#include <string.h>

namespace {

/* One model and its two ends. */
struct Stage {
    fbs::FbsModel *fbs = nullptr;
    dl::Model *model = nullptr;
    dl::image::ImagePreprocessor *pre = nullptr;
    dl::detect::DetectPostprocessor *post = nullptr;
    dl::cls::ClsPostprocessor *cls = nullptr;

    void free_all()
    {
        delete post;
        delete cls;
        delete pre;
        delete model;
        delete fbs;
        *this = Stage();
    }
};

uint32_t now_us()
{
    return (uint32_t)esp_timer_get_time();
}

#if VE_UNPACK_FILTERS
} // namespace
namespace fbs {
int unpack_simd_filters(uint8_t *flatbuffer);
}
namespace {
#endif

/* "EDL2", mode, size, padding, then the FlatBuffer. */
bool open_stage(Stage &s, const uint8_t *blob, uint32_t len, char *err, size_t errlen)
{
    uint32_t mode, size;
    if (!blob || len < 16 || memcmp(blob, "EDL2", 4) != 0) {
        snprintf(err, errlen, "not an EDL2 model");
        return false;
    }
    memcpy(&mode, blob + 4, 4);
    memcpy(&size, blob + 8, 4);
    if (mode != 0 || size + 16 > len || ((uintptr_t)blob & 15)) {
        snprintf(err, errlen, "encrypted, cut short or unaligned model");
        return false;
    }
#if VE_UNPACK_FILTERS
    /* the simulator: a copy of the model, its filters unpacked for the C
     * kernels; the FbsModel frees it (auto_free) */
    uint8_t *copy = (uint8_t *)heap_caps_aligned_alloc(16, size, MALLOC_CAP_SPIRAM);
    if (!copy) {
        snprintf(err, errlen, "no memory for the model");
        return false;
    }
    memcpy(copy, blob + 16, size);
    fbs::unpack_simd_filters(copy);
    s.fbs = new fbs::FbsModel(copy, size, fbs::MODEL_LOCATION_IN_SDCARD, false, false, true, false);
#else
    s.fbs = new fbs::FbsModel(blob + 16, size, fbs::MODEL_LOCATION_IN_SDCARD, false, false, false, false);
#endif
    s.model = new dl::Model(s.fbs, 0, dl::MEMORY_MANAGER_GREEDY);
    if (s.model->get_inputs().empty() || s.model->get_outputs().empty()) {
        snprintf(err, errlen, "the model did not build (out of memory, or an operator esp-dl lacks)");
        return false;
    }
    s.model->minimize();
    return true;
}

const std::vector<dl::detect::anchor_point_stage_t> POINT_STAGES = {{8, 8, 4, 4}, {16, 16, 8, 8}, {32, 32, 16, 16}};

} // namespace

struct ve_net {
    ve_kind_t kind;
    Stage s[2];
    float thr;
    uint16_t *packed = nullptr;   /* the frame without row padding */
    size_t packed_len = 0;
    /* text */
    pp_ocr_v6::DetPostprocessor *det_post = nullptr;
    pp_ocr_v6::RecCTCPostprocessor *rec_post = nullptr;
    dl::image::img_t letterbox = {};   /* det's input, RGB888 */
    uint8_t *rgb = nullptr;            /* the frame as RGB888 */
    size_t rgb_len = 0;
    std::vector<std::string> texts;    /* the last run's, in its boxes' order */
};

static void net_close(ve_net_t *net)
{
    if (!net) return;
    delete net->det_post;
    delete net->rec_post;
    heap_caps_free(net->letterbox.data);
    heap_caps_free(net->rgb);
    net->s[0].free_all();
    net->s[1].free_all();
    heap_caps_free(net->packed);
    delete net;
}

static ve_net_t *net_open(ve_kind_t kind, const uint8_t *const *blobs, const uint32_t *lens, int nblobs, char *err,
                          size_t errlen)
{
    char dummy[8];
    if (!err) {
        err = dummy;
        errlen = sizeof dummy;
    }
    int need = kind == VE_K_FACE || kind == VE_K_TEXT ? 2 : 1;
    if (kind < 0 || kind >= VE_K_COUNT || nblobs < need) {
        snprintf(err, errlen, "kind %d wants %d models, got %d", (int)kind, need, nblobs);
        return nullptr;
    }
    ve_net_t *net = new ve_net_t();
    net->kind = kind;
    bool ok = open_stage(net->s[0], blobs[0], lens[0], err, errlen);
    if (ok && (kind == VE_K_FACE || kind == VE_K_TEXT || (kind == VE_K_HAND && nblobs > 1)))
        ok = open_stage(net->s[1], blobs[1], lens[1], err, errlen);
    if (!ok) {
        net_close(net);
        return nullptr;
    }
    Stage &a = net->s[0], &b = net->s[1];
    switch (kind) {
    case VE_K_FACE:
        /* human_face_detect: MSR finds candidates at 120x160, MNP checks each at 48x48 */
        net->thr = 0.5f;
        a.pre = new dl::image::ImagePreprocessor(a.model, {0, 0, 0}, {1, 1, 1}, true);
        a.post = new dl::detect::MSRPostprocessor(
            a.model, a.pre, 0.5f, 0.5f, 10, {{8, 8, 9, 9, {{16, 16}, {32, 32}}}, {16, 16, 9, 9, {{64, 64}, {128, 128}}}});
        b.pre = new dl::image::ImagePreprocessor(b.model, {0, 0, 0}, {1, 1, 1}, true);
        b.post = new dl::detect::MNPPostprocessor(b.model, b.pre, 0.5f, 0.5f, 10, {{1, 1, 0, 0, {{48, 48}}}});
        break;
    case VE_K_PERSON:
        net->thr = 0.7f;
        a.pre = new dl::image::ImagePreprocessor(a.model, {0, 0, 0}, {1, 1, 1});
        a.post = new dl::detect::PicoPostprocessor(a.model, a.pre, 0.7f, 0.5f, 10, POINT_STAGES);
        break;
    case VE_K_COCO:
        net->thr = 0.25f;
        a.pre = new dl::image::ImagePreprocessor(a.model, {0, 0, 0}, {255, 255, 255});
        a.pre->enable_letterbox({114, 114, 114});
        a.post = new dl::detect::yolo11PostProcessor(a.model, a.pre, 0.25f, 0.7f, 10, POINT_STAGES);
        break;
    case VE_K_HAND:
        net->thr = 0.25f;
        a.pre = new dl::image::ImagePreprocessor(a.model, {0, 0, 0}, {255, 255, 255});
        a.pre->enable_letterbox({114, 114, 114});
        a.post = new dl::detect::ESPDetPostProcessor(a.model, a.pre, 0.25f, 0.5f, 10, POINT_STAGES);
        if (b.model) {
            b.pre = new dl::image::ImagePreprocessor(b.model, {123.675f, 116.28f, 103.53f}, {58.395f, 57.12f, 57.375f});
            b.cls = new dl::cls::HandGestureClsPostprocessor(b.model, 1, std::numeric_limits<float>::lowest(), true);
        }
        break;
    case VE_K_TEXT: {
        /* pp_ocr_v6.cpp's Det and Rec: ImageNet's means for det, [-1, 1] for rec */
        net->thr = 0.5f;
        a.pre = new dl::image::ImagePreprocessor(a.model, {123.675f, 116.28f, 103.53f}, {58.395f, 57.12f, 57.375f},
                                                 true);
        net->det_post = new pp_ocr_v6::DetPostprocessor(a.model);
        auto *in = a.pre->get_model_input();
        int mh = in->shape[1], mw = in->shape[2];
        net->letterbox = {heap_caps_aligned_alloc(16, (size_t)mw * mh * 3, MALLOC_CAP_SPIRAM), (uint16_t)mw,
                          (uint16_t)mh, dl::image::DL_IMAGE_PIX_TYPE_RGB888};
        b.pre = new dl::image::ImagePreprocessor(b.model, {127.5f, 127.5f, 127.5f}, {127.5f, 127.5f, 127.5f}, true);
        net->rec_post = new pp_ocr_v6::RecCTCPostprocessor(b.model);
        if (!net->letterbox.data) {
            snprintf(err, errlen, "no memory for the detector's input (%dx%d)", mw, mh);
            net_close(net);
            return nullptr;
        }
        break;
    }
    default:
        break;
    }
    return net;
}

/* VE_K_TEXT: det on the whole frame, then rec on each line it found */
static int run_text(ve_net_t *net, const uint16_t *px, int w, int h, ve_box_t *out, int max, ve_times_t *times)
{
    ve_times_t t = {};
    uint32_t t0 = now_us();
    size_t need = (size_t)w * h * 3;
    if (need > net->rgb_len) {
        heap_caps_free(net->rgb);
        net->rgb = (uint8_t *)heap_caps_aligned_alloc(16, need, MALLOC_CAP_SPIRAM);
        net->rgb_len = net->rgb ? need : 0;
        if (!net->rgb) return -1;
    }
    for (size_t i = 0; i < (size_t)w * h; i++) {          /* RGB565 to RGB888, R first */
        uint16_t p = px[i];
        uint8_t r = (uint8_t)((p >> 11) & 31), g = (uint8_t)((p >> 5) & 63), b = (uint8_t)(p & 31);
        net->rgb[3 * i] = (uint8_t)((r << 3) | (r >> 2));
        net->rgb[3 * i + 1] = (uint8_t)((g << 2) | (g >> 4));
        net->rgb[3 * i + 2] = (uint8_t)((b << 3) | (b >> 2));
    }
    dl::image::img_t img = {net->rgb, (uint16_t)w, (uint16_t)h, dl::image::DL_IMAGE_PIX_TYPE_RGB888};
    Stage &a = net->s[0], &b = net->s[1];
    int mw = net->letterbox.width, mh = net->letterbox.height;
    float scale = std::min((float)mw / w, (float)mh / h);
    int rw = std::min(mw, std::max(1, (int)std::round(w * scale)));
    int rh = std::min(mh, std::max(1, (int)std::round(h * scale)));
    pp_ocr_v6::bilinear_letterbox_top_left(img, net->letterbox, rw, rh);
    a.pre->preprocess(net->letterbox);
    uint32_t t1 = now_us();
    a.model->run();
    uint32_t t2 = now_us();
#if defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    if (getenv("VE_DEBUG")) {                         /* the probability map, for ve_check.sh */
        dl::TensorBase *o = a.model->get_outputs().begin()->second;
        const int8_t *pr = (const int8_t *)o->data;
        int n = o->get_size(), hi = 0, mx = -128, mn = 127;
        for (int i = 0; i < n; i++) mx = std::max(mx, (int)pr[i]), mn = std::min(mn, (int)pr[i]), hi += pr[i] > 0;
        printf("det out %s exp %d: min %d max %d, %d of %d above 0\n", dl::vector_to_string(o->shape).c_str(), (int)
               o->exponent, mn, mx, hi, n);
    }
#endif
    std::vector<pp_ocr_v6::TextBox> boxes = net->det_post->postprocess(img, scale, mw, mh);
    uint32_t t3 = now_us();
    t.pre_us += t1 - t0;
    t.model_us += t2 - t1;
    t.post_us += t3 - t2;
#if defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    if (getenv("VE_DEBUG")) printf("det: %d boxes\n", (int)boxes.size());
#endif

    struct Line {
        ve_box_t box;
        std::string text;
    };
    std::vector<Line> lines;
    for (auto &tb : boxes) {
        uint32_t u0 = now_us();
        dl::image::img_t crop = pp_ocr_v6::get_rotate_crop_image(img, tb);
        if (!crop.data) continue;
        bool ready = pp_ocr_v6::resize_norm_img(crop, b.pre->get_model_input());
        heap_caps_free(crop.data);
        if (!ready) continue;
        uint32_t u1 = now_us();
        b.model->run();
        uint32_t u2 = now_us();
        float score = 0;
        std::string text = net->rec_post->postprocess(&score);
        uint32_t u3 = now_us();
        t.pre_us += u1 - u0;
        t.model_us += u2 - u1;
        t.post_us += u3 - u2;
#if defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
        if (getenv("VE_DEBUG")) printf("rec %.2f \"%s\"\n", score, text.c_str());
#endif
        if (score < net->thr || text.empty()) continue;
        Line l = {};
        int x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (int k = 0; k < 4; k++) {
            int x = tb.points[2 * k], y = tb.points[2 * k + 1];
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
        }
        l.box.x0 = (int16_t)std::max(0, x0);
        l.box.y0 = (int16_t)std::max(0, y0);
        l.box.x1 = (int16_t)std::min(w - 1, x1);
        l.box.y1 = (int16_t)std::min(h - 1, y1);
        l.box.score = score;
        l.text = std::move(text);
        lines.push_back(std::move(l));
    }
    /* reading order: by line (tops within half a line's height), then left to right */
    std::sort(lines.begin(), lines.end(), [](const Line &p, const Line &q) {
        int hp = p.box.y1 - p.box.y0, hq = q.box.y1 - q.box.y0;
        int tol = std::max(4, std::min(hp, hq) / 2);
        if (std::abs(p.box.y0 - q.box.y0) > tol) return p.box.y0 < q.box.y0;
        return p.box.x0 < q.box.x0;
    });
    net->texts.clear();
    int n = 0;
    for (auto &l : lines) {
        if (n >= max) break;
        out[n++] = l.box;
        net->texts.push_back(std::move(l.text));
    }
    if (times) *times = t;
    return n;
}

static int net_text(ve_net_t *net, int i, char *out, int n)
{
    if (!net || i < 0 || i >= (int)net->texts.size() || !out || n <= 0) return -1;
    int l = (int)std::min((size_t)n - 1, net->texts[i].size());
    memcpy(out, net->texts[i].data(), l);
    out[l] = 0;
    return l;
}

static int gesture_index(const char *name)
{
    static const char *const names[VE_G_COUNT] = {"one", "two", "three", "four", "five", "like",
                                                  "ok", "no_gesture", "call", "dislike", "no_hand"};
    for (int i = 0; i < VE_G_COUNT; i++)
        if (name && strcmp(name, names[i]) == 0) return i;
    return VE_G_NONE;
}

static int net_run(ve_net_t *net, const uint16_t *px, int w, int h, int stride_px, ve_box_t *out, int max,
                   ve_times_t *times)
{
    if (!net || !px || w <= 0 || h <= 0 || stride_px < w) return -1;
    ve_times_t t = {};
    if (stride_px != w) {
        size_t need = (size_t)w * h * 2;
        if (need > net->packed_len) {
            heap_caps_free(net->packed);
            net->packed = (uint16_t *)heap_caps_aligned_alloc(16, need, MALLOC_CAP_SPIRAM);
            net->packed_len = net->packed ? need : 0;
            if (!net->packed) return -1;
        }
        for (int y = 0; y < h; y++) memcpy(net->packed + (size_t)y * w, px + (size_t)y * stride_px, (size_t)w * 2);
        px = net->packed;
    }
    if (net->kind == VE_K_TEXT) return run_text(net, px, w, h, out, max, times);
    dl::image::img_t img = {(void *)px, (uint16_t)w, (uint16_t)h, dl::image::DL_IMAGE_PIX_TYPE_RGB565LE};

    Stage &a = net->s[0], &b = net->s[1];
    uint32_t t0 = now_us();
    a.pre->preprocess(img);
    uint32_t t1 = now_us();
    a.model->run();
    uint32_t t2 = now_us();
    a.post->clear_result();
    a.post->postprocess();
    a.post->nms();
    std::list<dl::detect::result_t> *res = &a.post->get_result(w, h);
    uint32_t t3 = now_us();
    t.pre_us += t1 - t0;
    t.model_us += t2 - t1;
    t.post_us += t3 - t2;

    if (net->kind == VE_K_FACE) {
        /* each candidate squared and checked by MNP, as human_face_detect's MNP::run */
        b.post->clear_result();
        for (auto &c : *res) {
            int cx = (c.box[0] + c.box[2]) >> 1, cy = (c.box[1] + c.box[3]) >> 1;
            int side = DL_MAX(c.box[2] - c.box[0], c.box[3] - c.box[1]);
            c.box[0] = cx - (side >> 1);
            c.box[1] = cy - (side >> 1);
            c.box[2] = c.box[0] + side;
            c.box[3] = c.box[1] + side;
            c.limit_box(w, h);
            uint32_t u0 = now_us();
            b.pre->preprocess(img, c.box);
            uint32_t u1 = now_us();
            b.model->run();
            uint32_t u2 = now_us();
            b.post->postprocess();
            uint32_t u3 = now_us();
            t.pre_us += u1 - u0;
            t.model_us += u2 - u1;
            t.post_us += u3 - u2;
        }
        b.post->nms();
        res = &b.post->get_result(w, h);
    }

    int n = 0;
    for (auto &r : *res) {
        if (n >= max) break;
        ve_box_t &o = out[n];
        memset(&o, 0, sizeof o);
        o.x0 = (int16_t)r.box[0];
        o.y0 = (int16_t)r.box[1];
        o.x1 = (int16_t)r.box[2];
        o.y1 = (int16_t)r.box[3];
        o.score = r.score;
        o.cls = (int16_t)r.category;
        int nk = (int)r.keypoint.size() / 2;
        if (nk > 5) nk = 5;
        o.nkp = (int16_t)nk;
        for (int k = 0; k < nk * 2; k++) o.kp[k] = (int16_t)r.keypoint[k];
        if (net->kind == VE_K_HAND && b.model) {
            std::vector<int> crop = {r.box[0], r.box[1], r.box[2], r.box[3]};
            uint32_t u0 = now_us();
            b.pre->preprocess(img, crop);
            uint32_t u1 = now_us();
            b.model->run();
            uint32_t u2 = now_us();
            std::vector<dl::cls::result_t> &g = b.cls->postprocess();
            uint32_t u3 = now_us();
            t.pre_us += u1 - u0;
            t.model_us += u2 - u1;
            t.post_us += u3 - u2;
            o.cls = (int16_t)(g.empty() ? VE_G_NONE : gesture_index(g[0].cat_name));
            o.cls_score = g.empty() ? 0 : g[0].score;
        }
        n++;
    }
    if (times) *times = t;
    return n;
}

static void net_set_threshold(ve_net_t *net, float score)
{
    if (!net || score <= 0 || score >= 1) return;
    net->thr = score;
    if (net->kind == VE_K_TEXT) return;                /* text: rec's score, kept in thr */
    /* faces: the threshold is MNP's, the one that decides; MSR keeps its own */
    Stage &s = net->kind == VE_K_FACE ? net->s[1] : net->s[0];
    if (s.post) s.post->set_score_thr(score);
}

static float net_threshold(ve_net_t *net)
{
    return net ? net->thr : 0;
}

static const ve_api_t API = {
    VE_ABI, net_open, net_close, net_run, net_set_threshold, net_threshold, net_text,
};

#ifndef AOS_SIM
/* The loader does not run a module's .init_array (CAS found it first,
 * apps/cas/engine/cas_end.c): esp-dl's globals with constructors (this
 * file's POINT_STAGES, its operator registry) would stay empty. They run
 * once, before the first use, between two markers: this one, sorted first,
 * and ve_ctors_end.c's, the last object of the link. */
typedef void (*ve_ctor_t)(void);
__attribute__((used, section(".init_array.00000"))) static const ve_ctor_t ve_ctor_begin[1] = {0};
extern "C" const ve_ctor_t ve_ctor_end[];

static void run_ctors(void)
{
    static bool done;
    if (done) return;
    done = true;
    for (const ve_ctor_t *f = ve_ctor_begin + 1; f < ve_ctor_end; f++)
        if (*f && *f != (ve_ctor_t)-1) (*f)();
}
#endif

extern "C" __attribute__((visibility("default"))) const ve_api_t *ve_module_api(void)
{
#ifndef AOS_SIM
    run_ctors();
#endif
    return &API;
}
