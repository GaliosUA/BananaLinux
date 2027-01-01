/* ocr_lookup.c: Tier 1 on-demand OCR+dictionary lookup (Safir VOCR + Kotonohate/JMdict).
 * Runs when the in-game menu is open (game paused). */
#include "ocr_lookup.h"
#ifdef DSFLIP_OCR

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>

#include "safir_ocr.h"
#include "safir_dict.h"
#include "safir_text.h"
#include "safir_ledger.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBIW_WINDOWS_UTF8
#include "stb_image_write.h"

static SafirOcrBackend *g_be;
static SafirDict g_dict;
static bool g_have_dict;
static bool g_ready;
static char g_err[160];
static uint8_t *g_page_cache; /* heap, 8xL2 pages */

static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void set_err(const char *s) {
    if (!s) s = "";
    snprintf(g_err, sizeof(g_err), "%s", s);
}

const char *ocr_lookup_last_error(void) { return g_err[0] ? g_err : "ok"; }
int ocr_lookup_ready(void) { return g_ready; }

static void jpeg_cb(void *ctx, void *data, int size) {
    /* ctx is (void*[2]) { uint8_t** buf, size_t* len, size_t* cap } encoded as a small struct */
    struct { uint8_t *buf; size_t len; size_t cap; } *b = ctx;
    if (b->len + (size_t)size > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 65536;
        while (ncap < b->len + (size_t)size) ncap *= 2;
        uint8_t *nb = (uint8_t *)realloc(b->buf, ncap);
        if (!nb) return;
        b->buf = nb; b->cap = ncap;
    }
    memcpy(b->buf + b->len, data, (size_t)size);
    b->len += (size_t)size;
}

static uint8_t *encode_jpeg_gray(const uint8_t *gray, int w, int h, size_t *out_len) {
    /* stb_image_write expects interleaved channels; expand gray->RGB. */
    uint8_t *rgb = (uint8_t *)malloc((size_t)w * h * 3);
    if (!rgb) return NULL;
    for (int i = 0; i < w * h; i++) { rgb[i*3] = rgb[i*3+1] = rgb[i*3+2] = gray[i]; }
    struct { uint8_t *buf; size_t len; size_t cap; } ctx = {0};
    int ok = stbi_write_jpg_to_func(jpeg_cb, &ctx, w, h, 3, rgb, 92);
    free(rgb);
    if (!ok || !ctx.buf) { free(ctx.buf); return NULL; }
    *out_len = ctx.len;
    return ctx.buf;
}

static uint8_t *upscale_gray(const uint8_t *src, int w, int h, int scale, int *ow, int *oh) {
    *ow = w * scale; *oh = h * scale;
    uint8_t *dst = (uint8_t *)malloc((size_t)(*ow) * (*oh));
    if (!dst) return NULL;
    if (scale <= 1) { memcpy(dst, src, (size_t)w * h); return dst; }
    for (int y = 0; y < *oh; y++) {
        float sy = (y + 0.5f) / scale - 0.5f;
        int y0 = (int)sy; if (y0 < 0) y0 = 0; int y1 = y0 + 1; if (y1 >= h) y1 = h - 1;
        float fy = sy - y0; if (fy < 0) fy = 0;
        for (int x = 0; x < *ow; x++) {
            float sx = (x + 0.5f) / scale - 0.5f;
            int x0 = (int)sx; if (x0 < 0) x0 = 0; int x1 = x0 + 1; if (x1 >= w) x1 = w - 1;
            float fx = sx - x0; if (fx < 0) fx = 0;
            float v00 = src[y0*w + x0], v10 = src[y0*w + x1];
            float v01 = src[y1*w + x0], v11 = src[y1*w + x1];
            float v = (v00*(1-fx) + v10*fx)*(1-fy) + (v01*(1-fx) + v11*fx)*fy;
            int iv = (int)(v + 0.5f); if (iv < 0) iv = 0; if (iv > 255) iv = 255;
            dst[y*(*ow) + x] = (uint8_t)iv;
        }
    }
    return dst;
}

static void fill_line_utf8(const SafirTextLine *tl, char *out, size_t out_cap) {
    if (!out_cap) return;
    out[0] = 0;
    safir_text_line_to_utf8(tl, out, out_cap);
}

/* Kotonohate glosses often end with "; related word1 word2 ..." (not useful in this UI). Trim it. */
static void trim_related_words(char *gloss) {
    char *last = NULL;
    for (char *p = gloss; *p; p++) {
        if ((unsigned char)p[0] == ';' && p[1] == ' ') last = p;
    }
    if (!last || last == gloss) return;
    /* only trim if tail looks like related-word list: CJK/kana/spaces/punctuation-like separators, no ASCII letters/digits/periods */
    int has_cjk = 0;
    for (unsigned char *p = (unsigned char *)(last + 2); *p; p++) {
        if (*p >= 0xE2) { has_cjk = 1; /* skip UTF-8 multibyte */ 
            if ((*p & 0xF0) == 0xE0) p += 2; else if ((*p & 0xF8) == 0xF0) p += 3;
            continue;
        }
        if (*p == ' ' || *p == '\t') continue;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '.' || *p == '(' || *p == ')' || *p == ':') return;
    }
    if (has_cjk) {
        /* trim trailing space before semicolon too */
        while (last > gloss && last[-1] == ' ') last--;
        *last = 0;
    }
}

int ocr_lookup_init(const char *model_path, const char *spotter_path, const char *dict_path) {
    if (g_ready) return 0;
    safir_ledger_init();
    SafirOcrConfig cfg = { SAFIR_DECODER_GREEDY, 1, 0.5f, false, SAFIR_TEXT_YOKO };
    g_be = safir_ocr_vocr_create(&cfg);
    if (!g_be) { set_err("backend create failed"); return -1; }
    safir_ocr_vocr_set_text_direction(SAFIR_TEXT_YOKO);
    if (spotter_path && spotter_path[0]) {
        bool ok = safir_ocr_vocr_load_spotter(spotter_path);
        safir_ocr_vocr_set_spotter_enabled(ok);
    }
    if (!model_path || !model_path[0] || !safir_ocr_vocr_load_file(g_be, model_path)) {
        const char *e = safir_ocr_vocr_last_error();
        set_err(e && e[0] ? e : "model load failed");
        return -1;
    }
    if (dict_path && dict_path[0]) {
        safir_pool_reset(POOL_DICT_INDEX);
        safir_pool_reset(POOL_UI_STATE);
        memset(&g_dict, 0, sizeof(g_dict));
        g_have_dict = safir_dict_load_file(&g_dict, dict_path);
        if (g_have_dict) {
            size_t pcsz = (size_t)SAFIR_L2_PAGE_SIZE * 8;
            g_page_cache = (uint8_t *)malloc(pcsz);
            if (g_page_cache) safir_dict_set_page_cache(&g_dict, g_page_cache, pcsz);
        } else set_err(safir_dict_last_error());
        /* dict failure is non-fatal: OCR still works */
    }
    g_ready = true;
    set_err("ok");
    return 0;
}

int ocr_lookup_run(const uint32_t *xrgb, int w, int h, int stride, int scale, OcrResult *out) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    out->src_w = w; out->src_h = h;
    if (!g_ready || !g_be) { snprintf(out->error, sizeof(out->error), "ocr not ready: %.120s", ocr_lookup_last_error()); return -1; }
    if (!xrgb || w <= 0 || h <= 0 || w > 4096 || h > 4096) { snprintf(out->error, sizeof(out->error), "bad image"); return -1; }
    /* a panel-sized frame (1024x768 with a border/shader) is several times the game's own
     * picture: fit it proportionally before OCR, or the prescan/spotter crawls on the
     * handheld's CPU. Never upscale. (Integer k-quantization used to turn 1024x768 into
     * 512x384 and drop small VN text.) Quality env: BANANAFRONT_OCR_QUALITY / OCR_QUALITY
     * = slow(1024x768)|normal(800x600, default)|fast(640x480). */
    int maxw = 800, maxh = 600;
    const char *q = getenv("BANANAFRONT_OCR_QUALITY");
    if (!q || !q[0]) q = getenv("OCR_QUALITY");
    if (q && q[0]) {
        if (strcmp(q, "slow") == 0 || strcmp(q, "1024x768") == 0) { maxw = 1024; maxh = 768; }
        else if (strcmp(q, "fast") == 0 || strcmp(q, "640x480") == 0) { maxw = 640; maxh = 480; }
        else { maxw = 800; maxh = 600; } /* normal / default */
    }
    int gw = w, gh = h;
    if (gw > maxw || gh > maxh) {
        int nw = maxw;
        int nh = (h * maxw + w / 2) / w;
        if (nh > maxh) {
            nh = maxh;
            nw = (w * maxh + h / 2) / h;
        }
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        gw = nw; gh = nh;
    }
    if (scale <= 0) scale = (gw < 400) ? 2 : 1;
    if (scale > 4) scale = 4;
    out->scale = scale;

    double t0 = now_ms();
    uint8_t *gray = (uint8_t *)malloc((size_t)gw * gh);
    if (!gray) { snprintf(out->error, sizeof(out->error), "oom gray"); return -1; }
    int xmap[1024];
    if (gw > (int)(sizeof(xmap) / sizeof(xmap[0]))) { free(gray); snprintf(out->error, sizeof(out->error), "ocr too wide"); return -1; }
    for (int x = 0; x < gw; x++) xmap[x] = (gw == w) ? x : (int)((long long)x * w / gw);
    for (int y = 0; y < gh; y++) {
        int sy = (gh == h) ? y : (int)((long long)y * h / gh);
        if (sy >= h) sy = h - 1;
        const uint32_t *row = (const uint32_t *)((const uint8_t *)xrgb + (size_t)sy * stride);
        uint8_t *dst = gray + (size_t)y * gw;
        for (int x = 0; x < gw; x++) {
            uint32_t px = row[xmap[x]];
            uint8_t r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
            dst[x] = (uint8_t)((r * 30 + g * 59 + b * 11) / 100);
        }
    }
    int ow=0, oh=0;
    uint8_t *scaled = upscale_gray(gray, gw, gh, scale, &ow, &oh);
    free(gray);
    if (!scaled) { snprintf(out->error, sizeof(out->error), "oom scale"); return -1; }

    size_t jpeg_len = 0;
    uint8_t *jpeg = encode_jpeg_gray(scaled, ow, oh, &jpeg_len);
    free(scaled);
    if (!jpeg) { snprintf(out->error, sizeof(out->error), "jpeg encode failed"); return -1; }

    size_t buf_cap = (size_t)ow * oh + 1024;
    uint8_t *buf = (uint8_t *)malloc(buf_cap);
    if (!buf) { free(jpeg); snprintf(out->error, sizeof(out->error), "oom buf"); return -1; }

    SafirRect region = { 0, 0, (uint16_t)ow, (uint16_t)oh };
    SafirScanPlan plan; memset(&plan, 0, sizeof(plan));
    double t1 = now_ms();
    int plan_rc = safir_scan_prepare(jpeg, jpeg_len, region, buf, buf_cap, false, &plan);
    free(jpeg);
    out->prep_ms = (float)(now_ms() - t1);
    if (plan_rc != 0) {
        free(buf);
        snprintf(out->error, sizeof(out->error), "scan plan rc=%d", plan_rc);
        out->total_ms = (float)(now_ms() - t0);
        return -1;
    }

    SafirOcrResult res; memset(&res, 0, sizeof(res));
    double t2 = now_ms();
    bool ok = safir_ocr_vocr_recognize_plan(g_be, buf, &plan, &res);
    out->recog_ms = (float)(now_ms() - t2);
    free(buf);

    if (!ok) {
        snprintf(out->error, sizeof(out->error), "%s", safir_ocr_vocr_last_error());
        out->total_ms = (float)(now_ms() - t0);
        return -1;
    }

    /* Join visual line wraps so dictionary lookup sees full words across newlines. */
    safir_join_wrapped_lines(&res);

    int nlines = (int)res.line_count;
    if (nlines > OCR_MAX_LINES) nlines = OCR_MAX_LINES;
    out->n_lines = nlines;
    for (int li = 0; li < nlines; li++) {
        const SafirTextLine *tl = &res.lines[li];
        OcrLine *ol = &out->lines[li];
        fill_line_utf8(tl, ol->text, sizeof(ol->text));
        /* average char confidence */
        if (tl->char_count > 0) {
            float s = 0; for (int c = 0; c < tl->char_count; c++) s += tl->chars[c].confidence;
            ol->conf = s / tl->char_count;
        }
        if (g_have_dict && tl->char_count > 0) {
            uint16_t starts[SAFIR_MAX_CHARS_PER_LINE], lens[SAFIR_MAX_CHARS_PER_LINE];
            size_t ns = safir_dict_segment_line(&g_dict, tl, starts, lens, SAFIR_MAX_CHARS_PER_LINE);
            int nw = (int)ns; if (nw > OCR_MAX_WORDS) nw = OCR_MAX_WORDS;
            ol->n_words = nw;
            for (int wi = 0; wi < nw; wi++) {
                SafirTextLine piece; memset(&piece, 0, sizeof(piece));
                unsigned st = starts[wi], ln = lens[wi];
                if (st + ln > tl->char_count) ln = tl->char_count - st;
                memcpy(piece.chars, &tl->chars[st], ln * sizeof(SafirCharBox));
                piece.char_count = (uint16_t)ln;
                ol->words[wi].start = (uint16_t)st;
                ol->words[wi].count = (uint16_t)ln;
                fill_line_utf8(&piece, ol->words[wi].word, sizeof(ol->words[wi].word));
                SafirDictMatch ms[OCR_MAX_MATCHES];
                size_t n = safir_dict_lookup_all(&g_dict, tl, (uint16_t)st, ms, OCR_MAX_MATCHES);
                ol->words[wi].n_matches = (int)n;
                for (int mi = 0; mi < (int)n; mi++) {
                    OcrMatch *m = &ol->words[wi].matches[mi];
                    safir_dict_read_entry(&g_dict, &ms[mi], m->headword, sizeof(m->headword),
                                          m->reading, sizeof(m->reading), m->gloss, sizeof(m->gloss));
                    trim_related_words(m->gloss);
                    m->freq = ms[mi].freq_rank;
                    m->pos_mask = ms[mi].pos_mask;
                    m->pitch_mask = ms[mi].pitch_mask;
                }
            }
        }
    }

    snprintf(out->error, sizeof(out->error), "ok");
    out->total_ms = (float)(now_ms() - t0);
    return 0;
}

void ocr_lookup_shutdown(void) {
    /* Safir backend doesn't expose a destroy in this API; process-lifetime for now. */
    g_ready = false;
    g_be = NULL;
    g_have_dict = false;
}

#else /* !DSFLIP_OCR */

int ocr_lookup_init(const char *model_path, const char *spotter_path, const char *dict_path) {
    (void)model_path; (void)spotter_path; (void)dict_path; return -1;
}
int ocr_lookup_ready(void) { return 0; }
int ocr_lookup_run(const uint32_t *xrgb, int w, int h, int stride, int scale, OcrResult *out) {
    (void)xrgb; (void)w; (void)h; (void)stride; (void)scale;
    if (out) { out->n_lines = 0; out->error[0] = 0; }
    return -1;
}
const char *ocr_lookup_last_error(void) { return "OCR not compiled in"; }
void ocr_lookup_shutdown(void) {}

#endif
