#ifndef PROXY_POOL_H
#define PROXY_POOL_H

#include "download_engine.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct DtProxyPool {
    DtProxyPoolEntry *entries;
    size_t            count;
    size_t            cap;
    size_t            rr_cursor;
} DtProxyPool;

void dt_proxy_pool_init(DtProxyPool *pool);
void dt_proxy_pool_free(DtProxyPool *pool);

bool dt_proxy_pool_set_all(DtProxyPool *pool, const DtProxyPoolEntry *entries, size_t count);
bool dt_proxy_pool_append(DtProxyPool *pool, const DtProxyPoolEntry *entry);
bool dt_proxy_pool_remove(DtProxyPool *pool, int64_t entry_id);
bool dt_proxy_pool_set_enabled(DtProxyPool *pool, int64_t entry_id, bool enabled);

/*
 * Selects an eligible enabled proxy according to `strategy` (`ROUND_ROBIN` or
 * `FAILOVER`), skipping entries currently in cooldown (`cooldown_until > now`).
 * Returns false if no enabled proxy exists.
 */
bool dt_proxy_pool_pick(DtProxyPool *pool,
                        DtProxyPoolStrategy strategy,
                        int64_t now,
                        int64_t *out_entry_id,
                        char *out_url,
                        size_t url_cap,
                        char *out_user,
                        size_t user_cap,
                        char *out_pass,
                        size_t pass_cap);

void dt_proxy_pool_report_success(DtProxyPool *pool, int64_t entry_id);
void dt_proxy_pool_report_failure(DtProxyPool *pool,
                                  int64_t entry_id,
                                  int64_t now,
                                  int64_t cooldown_sec);

bool dt_proxy_pool_has_alternative(const DtProxyPool *pool, int64_t exclude_id, int64_t now);

#endif /* PROXY_POOL_H */
