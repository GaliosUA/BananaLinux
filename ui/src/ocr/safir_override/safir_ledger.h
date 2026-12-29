#ifndef SAFIR_LEDGER_H
#define SAFIR_LEDGER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Tier 1 (RG DS Plus): on-demand OCR while paused. Budgets sized for VOCR6.2_N_w8g2 (~1.19MB)
 * + 512x384 upscaled DS frame scratch + dict index. Kept modest to avoid large BSS. */
#define SAFIR_POOL_OCR_WEIGHTS_MAX_BYTES   2000000ULL /* N model ~1.19MB + backend */
#define SAFIR_POOL_OCR_SCRATCH_MAX_BYTES   1024000ULL /* 512x384 scan/spotter scratch */
#define SAFIR_POOL_DICT_INDEX_MAX_BYTES     256000ULL
#define SAFIR_POOL_UI_STATE_MAX_BYTES       128000ULL

#define SAFIR_TOTAL_BUDGET_MAX_BYTES       3404000ULL

typedef enum SafirPool {
    POOL_OCR_WEIGHTS = 0,
    POOL_OCR_SCRATCH = 1,
    POOL_DICT_INDEX  = 2,
    POOL_UI_STATE    = 3,
    POOL_COUNT       = 4
} SafirPool;

typedef struct SafirPoolStats {
    const char *name;
    size_t capacity;
    size_t used;
    size_t high_watermark;
    size_t alloc_count;
} SafirPoolStats;

void safir_ledger_init(void);
void *safir_alloc(SafirPool pool, size_t bytes);
void safir_pool_reset(SafirPool pool);
void safir_pool_rewind(SafirPool pool, size_t mark);
bool safir_pool_attach(SafirPool pool, void *buf, size_t cap);
void safir_ledger_dump_stats(void);
bool safir_ledger_get_stats(SafirPool pool, SafirPoolStats *out_stats);
size_t safir_pool_used(SafirPool pool);
size_t safir_pool_capacity(SafirPool pool);
size_t safir_ledger_total_used(void);
size_t safir_ledger_total_capacity(void);

#ifdef __cplusplus
}
#endif

#endif /* SAFIR_LEDGER_H */
