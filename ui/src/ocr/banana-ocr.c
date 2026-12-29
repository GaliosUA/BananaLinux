/* banana-ocr: OCR for RetroArch games, driven by banana-ui's game panel.
 * Usage: banana-ocr <screenshot.png>
 * Reads the PNG RetroArch saved, runs Safir VOCR + dictionary, and speaks the same
 * tab-separated stdout protocol as BananaFront's panel OCR (OCRBEGIN/OCRWORD/OCRSEL/
 * OCRFAIL/OCRMSG/OCREND); commands arrive on stdin (OCRSEL_PANEL/OCR_PREV/OCR_NEXT/
 * OCR_MATCH_PREV/OCR_MATCH_NEXT/OCR_SEND/OCR_CLOSE).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <png.h>

#include "ocr_lookup.h"
#include "anki_net.h"
#include "safir_anki.h"

static int ocr_have, ocr_scroll;
static char ocr_msg[128];
static int ocr_sel;
static int ocr_match_sel;
static int ocr_flat_n;
static char ocr_anki_msg[128];

static OcrResult ocr_res;
static int ocr_flat_line[OCR_MAX_LINES * OCR_MAX_WORDS];
static int ocr_flat_word[OCR_MAX_LINES * OCR_MAX_WORDS];

static void ocr_build_flat(void) {
    ocr_flat_n = 0;
    for (int li = 0; li < ocr_res.n_lines; li++) {
        OcrLine *ol = &ocr_res.lines[li];
        for (int wi = 0; wi < ol->n_words; wi++) {
            if (ol->words[wi].n_matches <= 0) continue;
            if (ocr_flat_n >= OCR_MAX_LINES * OCR_MAX_WORDS) return;
            ocr_flat_line[ocr_flat_n] = li;
            ocr_flat_word[ocr_flat_n] = wi;
            ocr_flat_n++;
        }
    }
}

static const char *ocr_dict_name(void) {
    const char *d = getenv("BANANAFRONT_OCR_DICT");
    if (!d || !d[0]) d = getenv("DSFLIP_OCR_DICT");
    if (!d || !d[0]) return "kotonohate_en.bin";
    if (strcmp(d, "jmdict") == 0) return "dict.bin";
    if (strcmp(d, "kotonohate_jp") == 0) return "kotonohate_jp.bin";
    if (strcmp(d, "kotonohate_en") == 0) return "kotonohate_en.bin";
    return "kotonohate_en.bin";
}
/* the selected dictionary's name/language for the Anki card's definition header */
static const char *ocr_dict_label(void) {
    const char *n = ocr_dict_name();
    if (!strcmp(n, "kotonohate_en.bin")) return "Kotonohate EN";
    if (!strcmp(n, "kotonohate_jp.bin")) return "Kotonohate JP";
    return "JMdict";
}
static const char *ocr_dict_lang(void) { return !strcmp(ocr_dict_name(), "kotonohate_jp.bin") ? "ja" : "en"; }
static int ocr_file_at(const char *dir, const char *name) {
    char path[560]; snprintf(path, sizeof(path), "%s/%s", dir, name);
    return access(path, R_OK) == 0;
}

static int ocr_init_once(void) {
    static int ok;
    if (ok) return 1;   /* a failed init is retried on the next open (and its error shown again) */
    const char *cands[3];
    cands[0] = getenv("BANANAFRONT_OCR_DIR");
    if (!cands[0] || !cands[0][0]) cands[0] = getenv("DSFLIP_OCR_DIR");
    if (!cands[0] || !cands[0][0]) cands[0] = getenv("BANANADS_OCR_DIR");
    cands[1] = "/data/banana/ocr";
    cands[2] = "/usr/share/superdrastic/ocr";
    const char *dir = NULL;
    for (int i = 0; i < 3 && !dir; i++)
        if (cands[i] && cands[i][0] && ocr_file_at(cands[i], "VOCR6.2_N_w8g2.vocr") && ocr_file_at(cands[i], ocr_dict_name())) dir = cands[i];
    for (int i = 0; i < 3 && !dir; i++)
        if (cands[i] && cands[i][0] && ocr_file_at(cands[i], "VOCR6.2_N_w8g2.vocr")) dir = cands[i];
    if (!dir) dir = cands[0] && cands[0][0] ? cands[0] : cands[1];
    char model[512], spot[512], dict[512];
    snprintf(model, sizeof(model), "%s/VOCR6.2_N_w8g2.vocr", dir);
    snprintf(spot, sizeof(spot), "%s/textspot8_t64n8c16_w8.vtsp", dir);
    snprintf(dict, sizeof(dict), "%s/%s", dir, ocr_dict_name());
    /* spotter/dict optional */
    if (access(model, R_OK) != 0) { snprintf(ocr_msg, sizeof(ocr_msg), "No OCR model: %.80s", model); return 0; }
    if (access(spot, R_OK) != 0) spot[0] = 0;
    if (access(dict, R_OK) != 0) dict[0] = 0;
    if (ocr_lookup_init(model, spot[0]?spot:NULL, dict[0]?dict:NULL) != 0) {
        snprintf(ocr_msg, sizeof(ocr_msg), "OCR init: %.100s", ocr_lookup_last_error());
        return 0;
    }
    ok = 1;
    return 1;
}

static void ocr_sentence_html(const char *line, int char_start, int char_count, char *out, size_t cap) {
    size_t o = 0; if (!cap) return; out[0] = 0;
    if (!line) return;
    int cp = 0; int bold = 0;
    const unsigned char *p = (const unsigned char *)line;
    while (*p && o + 8 < cap) {
        if (cp == char_start && char_count > 0 && !bold) { o += snprintf(out+o, cap-o, "<b>"); bold = 1; }
        if (bold && cp == char_start + char_count) { o += snprintf(out+o, cap-o, "</b>"); bold = 0; }
        unsigned c = *p;
        size_t n = 1;
        if ((c & 0x80) == 0) n = 1;
        else if ((c & 0xE0) == 0xC0) n = 2;
        else if ((c & 0xF0) == 0xE0) n = 3;
        else if ((c & 0xF8) == 0xF0) n = 4;
        size_t avail = 0; while (avail < n && p[avail]) avail++; n = avail ? avail : 1;
        if (n == 1) {
            char ch = (char)*p;
            if (ch == '&') o += snprintf(out+o, cap-o, "&amp;");
            else if (ch == '<') o += snprintf(out+o, cap-o, "&lt;");
            else if (ch == '>') o += snprintf(out+o, cap-o, "&gt;");
            else if (ch == '"') o += snprintf(out+o, cap-o, "&quot;");
            else if ((unsigned char)ch < 0x20) { /* skip control */ }
            else { out[o++] = ch; out[o] = 0; }
        } else {
            for (size_t i = 0; i < n && o + 2 < cap; i++) out[o++] = (char)p[i];
            out[o] = 0;
        }
        p += n;
        cp++;
    }
    if (bold && o + 5 < cap) { o += snprintf(out+o, cap-o, "</b>"); }
    if (o >= cap) o = cap - 1;
    out[o] = 0;
}

static void ocr_parse_server(char *host, size_t host_cap, uint16_t *port) {
    const char *s = getenv("BANANAFRONT_ANKI_SERVER");
    if (!s || !s[0]) s = getenv("OCR_ANKI_SERVER");
    if (!s || !s[0]) s = "192.168.1.104:8765";
    snprintf(host, host_cap, "%s", s);
    *port = 8765;
    /* strip scheme */
    char *p = strstr(host, "://");
    if (p) memmove(host, p + 3, strlen(p + 3) + 1);
    /* split host:port (last colon, but not IPv6) */
    char *colon = strrchr(host, ':');
    if (colon && strchr(colon, ']') == NULL) {
        char *end = NULL;
        long v = strtol(colon + 1, &end, 10);
        if (end && *end == 0 && v > 0 && v <= 65535) { *port = (uint16_t)v; *colon = 0; }
    }
    /* strip brackets for IPv6 */
    size_t hl = strlen(host);
    if (hl > 2 && host[0] == '[' && host[hl-1] == ']') { memmove(host, host+1, hl-2); host[hl-2] = 0; }
}

static int ocr_anki_post(const char *host, uint16_t port, const char *json, const char **body, size_t *body_len,
                         char *resp, size_t resp_cap, int timeout_ms) {
    *body = ""; *body_len = 0;
    char req[65536];
    size_t n = safir_anki_http_post(host, port, json, req, sizeof(req));
    if (n == 0) return 0;
    int got = anki_net_post(host, port, req, n, resp, resp_cap, timeout_ms);
    if (got <= 0) return 0;
    return safir_anki_http_status(resp, (size_t)got, body, body_len);
}

static void ocr_anki_send_selected(void) {
    ocr_anki_msg[0] = 0;
    if (!ocr_have || ocr_sel < 0 || ocr_sel >= ocr_flat_n) {
        snprintf(ocr_anki_msg, sizeof(ocr_anki_msg), "No word selected"); return;
    }
    OcrLine *ol = &ocr_res.lines[ocr_flat_line[ocr_sel]];
    OcrWord *ow = &ol->words[ocr_flat_word[ocr_sel]];
    if (ow->n_matches <= 0) { snprintf(ocr_anki_msg, sizeof(ocr_anki_msg), "No dictionary match"); return; }
    int mi = ocr_match_sel;
    if (mi < 0) mi = 0; if (mi >= ow->n_matches) mi = ow->n_matches - 1;
    OcrMatch *m = &ow->matches[mi];

    char host[128]; uint16_t port = 8765;
    ocr_parse_server(host, sizeof(host), &port);

    SafirAnkiSettings s; safir_anki_settings_default(&s);
    snprintf(s.host, sizeof(s.host), "%s", host);
    /* defaults; env overrides */
    const char *deck = getenv("BANANAFRONT_ANKI_DECK"); if (!deck || !*deck) deck = "Mining";
    const char *model = getenv("BANANAFRONT_ANKI_MODEL"); if (!model || !*model) model = "Kiku";
    const char *key = getenv("BANANAFRONT_ANKI_KEY"); if (!key) key = "";
    snprintf(s.deck, sizeof(s.deck), "%s", deck);
    snprintf(s.model, sizeof(s.model), "%s", model);
    snprintf(s.key, sizeof(s.key), "%s", key);
    s.audio = 1;
    s.check_duplicates = 1;

    static char resp[262144];
    static char req[65536];
    const char *body = NULL; size_t blen = 0;
    int st = 0;

    /* duplicate check (expression only) */
    if (s.check_duplicates) {
        size_t cn = safir_anki_can_add_request(&s, "Expression", m->headword[0] ? m->headword : ow->word, req, sizeof(req));
        if (cn) {
            st = ocr_anki_post(host, port, req, &body, &blen, resp, sizeof(resp), 3000);
            int can = safir_anki_parse_can_add(st, body, blen);
            if (can == 0) {
                snprintf(ocr_anki_msg, sizeof(ocr_anki_msg), "Anki: %s already exists", m->headword[0] ? m->headword : ow->word);
                return;
            }
        }
    }

    char sentence[1024]; sentence[0] = 0;
    ocr_sentence_html(ol->text, ow->start, ow->count, sentence, sizeof(sentence));
    char pitch_pos[128]; char pitch_cat[64]; pitch_pos[0] = 0; pitch_cat[0] = 0;
    safir_anki_pitch_fields(m->pitch_mask, m->reading[0] ? m->reading : m->headword, pitch_pos, sizeof(pitch_pos), pitch_cat, sizeof(pitch_cat));
    char freq[32]; freq[0] = 0;
    if (m->freq > 0) snprintf(freq, sizeof(freq), "%u", (unsigned)m->freq);

    SafirAnkiKikuFields f;
    memset(&f, 0, sizeof(f));
    f.expression = m->headword[0] ? m->headword : ow->word;
    f.reading = m->reading;
    f.definition = m->gloss;
    f.sentence_html = sentence[0] ? sentence : NULL;
    f.pitch_position = pitch_pos[0] ? pitch_pos : NULL;
    f.pitch_categories = pitch_cat[0] ? pitch_cat : NULL;
    f.frequency = freq[0] ? freq : NULL;
    f.freq_sort = freq[0] ? freq : NULL;
    f.misc_info = NULL;
    f.audio_filename = NULL;
    f.pos_mask = m->pos_mask;
    f.dict_name = ocr_dict_label();
    f.dict_lang = ocr_dict_lang();

    if (safir_anki_add_note_kiku_request2(&s, &f, req, sizeof(req), true) == 0) {
        snprintf(ocr_anki_msg, sizeof(ocr_anki_msg), "Anki: card too long"); return;
    }
    st = ocr_anki_post(host, port, req, &body, &blen, resp, sizeof(resp), 6000);
    char note_id[32] = {0};
    safir_anki_parse_note_id(st, body, blen, note_id, sizeof(note_id));
    char msg[160]; safir_anki_reply_message(st, body, blen, msg, sizeof(msg));
    if (strstr(msg, "Unsupported action") != NULL) {
        /* AnkiconnectAndroid has no createDeck: retry as plain addNote */
        if (safir_anki_add_note_kiku_request2(&s, &f, req, sizeof(req), false) != 0) {
            st = ocr_anki_post(host, port, req, &body, &blen, resp, sizeof(resp), 6000);
            note_id[0] = 0; safir_anki_parse_note_id(st, body, blen, note_id, sizeof(note_id));
            safir_anki_reply_message(st, body, blen, msg, sizeof(msg));
        }
    }

    /* audio: localaudio -> download -> storeMediaFile -> updateNoteFields */
    if (strstr(msg, "Added") != NULL && s.audio && note_id[0]) {
        char term[128]; char reading[128];
        snprintf(term, sizeof(term), "%s", f.expression ? f.expression : "");
        snprintf(reading, sizeof(reading), "%s", f.reading ? f.reading : "");
        char areq[1024];
        size_t rn = safir_anki_localaudio_request(host, port, term, reading, s.key, areq, sizeof(areq));
        char audio_name[96] = {0};
        if (rn) {
            int got = anki_net_post(host, port, areq, rn, resp, sizeof(resp), 4000);
            const char *abody = NULL; size_t ablen = 0; int ast = 0;
            if (got > 0) ast = safir_anki_http_status(resp, (size_t)got, &abody, &ablen);
            char url[1024]; url[0] = 0;
            if (safir_anki_parse_first_audio_url(ast, abody, ablen, url, sizeof(url))) {
                char aurl[1024]; aurl[0] = 0;
                if (safir_anki_rewrite_audio_url(url, host, port, aurl, sizeof(aurl))) {
                    const char *path = strstr(aurl, "://");
                    path = path ? strchr(path + 3, '/') : NULL;
                    if (path) {
                        int rw = snprintf(areq, sizeof(areq), "GET %s HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\n\r\n", path, host, (unsigned)port);
                        if (rw > 0 && (size_t)rw < sizeof(areq)) {
                            /* download audio into a temp buffer */
                            size_t acap = 256 * 1024;
                            char *abuf = (char *)malloc(acap);
                            if (abuf) {
                                int got2 = anki_net_post(host, port, areq, (size_t)rw, abuf, acap, 6000);
                                const char *afile = NULL; size_t alen = 0; int ast2 = 0;
                                if (got2 > 0) ast2 = safir_anki_http_status(abuf, (size_t)got2, &afile, &alen);
                                if (ast2 == 200 && afile && alen > 0 && alen < acap) {
                                    const char *ext = "mp3";
                                    const char *dot = strrchr(path, '.');
                                    if (dot) {
                                        if (strncmp(dot, ".aac", 4)==0) ext="aac";
                                        else if (strncmp(dot, ".m4a", 4)==0) ext="m4a";
                                        else if (strncmp(dot, ".ogg", 4)==0||strncmp(dot, ".oga", 4)==0||strncmp(dot, ".opus",5)==0) ext="ogg";
                                        else if (strncmp(dot, ".flac",5)==0) ext="flac";
                                        else if (strncmp(dot, ".wav",4)==0) ext="wav";
                                    }
                                    uint32_t h = 2166136261u;
                                    for (const unsigned char *pp=(const unsigned char*)term; *pp; pp++) h = (h ^ *pp) * 16777619u;
                                    for (const unsigned char *pp=(const unsigned char*)reading; *pp; pp++) h = (h ^ *pp) * 16777619u;
                                    char fname[64]; snprintf(fname, sizeof(fname), "safir_%08x.%s", h, ext);
                                    size_t b64cap = ((alen + 2) / 3) * 4 + 1;
                                    char *b64 = (char *)malloc(b64cap);
                                    if (b64 && safir_anki_base64((const uint8_t *)afile, alen, b64, b64cap) > 0) {
                                        char *sreq = (char *)malloc(b64cap + 1024);
                                        if (sreq) {
                                            size_t sn = safir_anki_store_media_request(&s, fname, b64, strlen(b64), sreq + 512, b64cap + 512);
                                            int hlen = 0;
                                            if (sn) hlen = snprintf(sreq, 512,
                                                "POST / HTTP/1.1\r\nHost: %s:%u\r\nContent-Type: application/json\r\n"
                                                "Content-Length: %zu\r\nConnection: close\r\n\r\n", host, (unsigned)port, sn);
                                            if (sn && hlen > 0 && hlen < 512) {
                                                memmove(sreq + hlen, sreq + 512, sn);
                                                int got3 = anki_net_post(host, port, sreq, (size_t)hlen + sn, resp, sizeof(resp), 8000);
                                                const char *rbody=NULL; size_t rblen=0; int rst=0;
                                                if (got3 > 0) rst = safir_anki_http_status(resp, (size_t)got3, &rbody, &rblen);
                                                if (!safir_anki_parse_result_string(rst, rbody, rblen, audio_name, sizeof(audio_name)))
                                                    audio_name[0] = 0;
                                            }
                                            free(sreq);
                                        }
                                    }
                                    free(b64);
                                }
                                free(abuf);
                            }
                        }
                    }
                }
            }
        }
        if (audio_name[0]) {
            char snd[160]; snprintf(snd, sizeof(snd), "[sound:%s]", audio_name);
            size_t un = safir_anki_update_note_field_request(&s, note_id, "ExpressionAudio", snd, req, sizeof(req));
            if (un) {
                (void)ocr_anki_post(host, port, req, &body, &blen, resp, sizeof(resp), 6000);
            }
            snprintf(ocr_anki_msg, sizeof(ocr_anki_msg), "Anki: added (+audio)");
        } else {
            snprintf(ocr_anki_msg, sizeof(ocr_anki_msg), "Anki: added (no audio)");
        }
        return;
    }

    snprintf(ocr_anki_msg, sizeof(ocr_anki_msg), "%s", msg[0] ? msg : "Anki: no response");
}

static void panel_clean(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    if (!cap) return;
    for (const char *p = src ? src : ""; *p && o + 1 < cap; p++) {
        char c = *p;
        dst[o++] = (c == '\t' || c == '\n' || c == '\r') ? ' ' : c;
    }
    dst[o] = 0;
}
static void emit_sel(void) {
    char hw[64] = "", rd[64] = "", gl[OCR_GLOSS_MAX] = "";
    int mi = 0, nm = 0;
    if (ocr_sel >= 0 && ocr_sel < ocr_flat_n) {
        OcrWord *ow = &ocr_res.lines[ocr_flat_line[ocr_sel]].words[ocr_flat_word[ocr_sel]];
        nm = ow->n_matches;
        if (nm > 0) {
            mi = ocr_match_sel; if (mi < 0) mi = 0; if (mi >= nm) mi = nm - 1;
            OcrMatch *m = &ow->matches[mi];
            panel_clean(hw, sizeof hw, m->headword[0] ? m->headword : ow->word);
            panel_clean(rd, sizeof rd, m->reading);
            panel_clean(gl, sizeof gl, m->gloss);
        }
    }
    printf("OCRSEL\t%d\t%d\t%d\t%s\t%s\t%s\n", ocr_sel, nm ? mi + 1 : 0, nm, hw, rd, gl);
    fflush(stdout);
}
static int sel_index(void) { return (ocr_sel >= 0 && ocr_sel < ocr_flat_n) ? ocr_sel : -1; }
static void do_sel(int i) {
    if (i < 0 || i >= ocr_flat_n) return;
    ocr_sel = i; ocr_match_sel = 0; ocr_scroll = 0; ocr_anki_msg[0] = 0;
    emit_sel();
}
static void do_match(int d) {
    if (ocr_sel < 0 || ocr_sel >= ocr_flat_n) return;
    OcrWord *ow = &ocr_res.lines[ocr_flat_line[ocr_sel]].words[ocr_flat_word[ocr_sel]];
    if (ow->n_matches <= 1) return;
    int n = ocr_match_sel + d;
    if (n < 0) n = ow->n_matches - 1;
    if (n >= ow->n_matches) n = 0;
    ocr_match_sel = n; ocr_scroll = 0; ocr_anki_msg[0] = 0;
    emit_sel();
}
static void do_send(void) {
    char clean[128];
    ocr_anki_send_selected();
    panel_clean(clean, sizeof clean, ocr_anki_msg);
    printf("OCRMSG\t%s\n", clean);
    fflush(stdout);
}

/* the screenshot as XRGB8888 rows (malloc'd) */
static uint32_t *read_png(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char sig[8];
    if (fread(sig, 1, 8, f) != 8 || png_sig_cmp(sig, 0, 8)) { fclose(f); return NULL; }
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png_create_info_struct(png);
    if (!png || !info) { fclose(f); return NULL; }
    if (setjmp(png_jmpbuf(png))) { png_destroy_read_struct(&png, &info, NULL); fclose(f); return NULL; }
    png_init_io(png, f);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);
    png_uint_32 W = 0, H = 0; int bitd = 0, color = 0;
    png_get_IHDR(png, info, &W, &H, &bitd, &color, NULL, NULL, NULL);
    png_set_expand(png);
    png_set_strip_16(png);
    png_set_add_alpha(png, 0xff, PNG_FILLER_AFTER);
    png_set_bgr(png);
    png_read_update_info(png, info);
    uint32_t *px = malloc((size_t)W * H * 4);
    if (!px) { png_destroy_read_struct(&png, &info, NULL); fclose(f); return NULL; }
    for (png_uint_32 y = 0; y < H; y++)
        png_read_row(png, (png_bytep)(px + (size_t)y * W), NULL);
    *w = (int)W; *h = (int)H;
    png_destroy_read_struct(&png, &info, NULL);
    fclose(f);
    return px;
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("OCRFAIL\tusage: banana-ocr <screenshot.png>\n"); fflush(stdout); return 1; }
    char clean[512];
    if (!ocr_init_once()) {
        remove(argv[1]);
        panel_clean(clean, sizeof clean, ocr_msg[0] ? ocr_msg : "OCR init failed");
        printf("OCRFAIL\t%s\n", clean);
        fflush(stdout);
        return 1;
    }
    int w = 0, h = 0;
    uint32_t *px = read_png(argv[1], &w, &h);
    remove(argv[1]);	/* temp screenshot: pixels are in memory now */
    if (!px || w <= 0 || h <= 0) {
        printf("OCRFAIL\tNo readable screenshot\n");
        fflush(stdout);
        return 1;
    }
    int rc = ocr_lookup_run(px, w, h, w * 4, 0, &ocr_res);
    free(px);
    if (rc != 0 || ocr_res.n_lines == 0 || ocr_flat_n <= 0) {
        /* ocr_lookup_run does not build the flat list; build it before judging */
        ocr_build_flat();
        if (rc != 0 || ocr_res.n_lines == 0 || ocr_flat_n <= 0) {
            panel_clean(clean, sizeof clean, ocr_res.error[0] ? ocr_res.error : "No Japanese text found");
            printf("OCRFAIL\t%s\n", clean);
            fflush(stdout);
            return 1;
        }
    } else {
        ocr_build_flat();
    }
    ocr_have = 1;
    ocr_sel = ocr_flat_n > 0 ? 0 : -1;
    ocr_match_sel = 0;
    ocr_anki_msg[0] = 0;
    panel_clean(clean, sizeof clean, ocr_res.n_lines > 0 ? ocr_res.lines[0].text : "");
    printf("OCRBEGIN\t%s\n", clean);
    for (int i = 0; i < ocr_flat_n; i++) {
        OcrWord *ow = &ocr_res.lines[ocr_flat_line[i]].words[ocr_flat_word[i]];
        char wbuf[OCR_TEXT_MAX];
        panel_clean(wbuf, sizeof wbuf, ow->word);
        printf("OCRWORD\t%d\t%s\n", i, wbuf);
    }
    emit_sel();
    printf("OCREND\n");
    fflush(stdout);

    char line[256];
    while (fgets(line, sizeof line, stdin)) {
        char cmd[64] = { 0 };
        const char *arg = "";
        sscanf(line, "%63s", cmd);
        const char *sp = strchr(line, ' ');
        if (sp) arg = sp + 1;
        if (!strcmp(cmd, "OCR_CLOSE")) break;
        else if (!strcmp(cmd, "OCRSEL_PANEL")) do_sel(atoi(arg));
        else if (!strcmp(cmd, "OCR_PREV")) do_sel(sel_index() - 1);
        else if (!strcmp(cmd, "OCR_NEXT")) do_sel(sel_index() + 1);
        else if (!strcmp(cmd, "OCR_MATCH_PREV")) do_match(-1);
        else if (!strcmp(cmd, "OCR_MATCH_NEXT")) do_match(1);
        else if (!strcmp(cmd, "OCR_SEND")) do_send();
    }
    return 0;
}
