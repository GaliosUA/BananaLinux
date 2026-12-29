#ifndef OCR_LOOKUP_H
#define OCR_LOOKUP_H
#include <stdint.h>
#include <stddef.h>

/* Tier 1 (WIP): on-demand OCR+dictionary lookup for the in-game menu.
 * Loads Safir VOCR model + Kotonohate/JMdict (VNPD) and recognizes JP text from a DS screen grab. */

#define OCR_MAX_LINES 16
#define OCR_MAX_WORDS 64
#define OCR_MAX_MATCHES 3
#define OCR_TEXT_MAX 256
#define OCR_GLOSS_MAX 384

typedef struct {
    char headword[64];
    char reading[64];
    char gloss[OCR_GLOSS_MAX];
    uint16_t freq;
    uint16_t pos_mask;
    uint16_t pitch_mask;
} OcrMatch;

typedef struct {
    char word[OCR_TEXT_MAX];
    uint16_t start; /* char offset in the source line (for sentence bolding) */
    uint16_t count; /* char length in the source line */
    OcrMatch matches[OCR_MAX_MATCHES];
    int n_matches;
} OcrWord;

typedef struct {
    char text[OCR_TEXT_MAX];
    float conf;
    OcrWord words[OCR_MAX_WORDS];
    int n_words;
} OcrLine;

typedef struct {
    OcrLine lines[OCR_MAX_LINES];
    int n_lines;
    int src_w, src_h, scale;
    float prep_ms, recog_ms, total_ms;
    char error[160];
} OcrResult;

/* Load model+spotter+dict once. Returns 0 on success. Paths may be NULL for spotter/dict. */
int ocr_lookup_init(const char *model_path, const char *spotter_path, const char *dict_path);
/* 1 if init succeeded and a model is ready. */
int ocr_lookup_ready(void);
/* Recognize text from an XRGB8888 image (w*h pixels, stride bytes per row). scale: 1-4 or 0=auto. */
int ocr_lookup_run(const uint32_t *xrgb, int w, int h, int stride, int scale, OcrResult *out);
/* Last error string (never NULL). */
const char *ocr_lookup_last_error(void);
void ocr_lookup_shutdown(void);

#endif
