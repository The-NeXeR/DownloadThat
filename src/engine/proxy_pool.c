#include "proxy_pool.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void dt_proxy_pool_init(DtProxyPool *pool) {
    if (!pool) return;
    memset(pool, 0, sizeof(*pool));
}

void dt_proxy_pool_free(DtProxyPool *pool) {
    if (!pool) return;
    free(pool->entries);
    memset(pool, 0, sizeof(*pool));
}

bool dt_proxy_pool_set_all(DtProxyPool *pool, const DtProxyPoolEntry *entries, size_t count) {
    if (!pool) return false;
    free(pool->entries);
    pool->entries = NULL;
    pool->count = 0;
    pool->cap = 0;
    pool->rr_cursor = 0;
    if (count == 0 || !entries) return true;

    pool->entries = (DtProxyPoolEntry *)malloc(count * sizeof(DtProxyPoolEntry));
    if (!pool->entries) return false;
    memcpy(pool->entries, entries, count * sizeof(DtProxyPoolEntry));
    pool->count = count;
    pool->cap = count;
    return true;
}

bool dt_proxy_pool_append(DtProxyPool *pool, const DtProxyPoolEntry *entry) {
    if (!pool || !entry) return false;
    if (pool->count == pool->cap) {
        size_t next = pool->cap ? pool->cap * 2 : 8;
        DtProxyPoolEntry *arr = (DtProxyPoolEntry *)realloc(pool->entries, next * sizeof(DtProxyPoolEntry));
        if (!arr) return false;
        pool->entries = arr;
        pool->cap = next;
    }
    pool->entries[pool->count++] = *entry;
    return true;
}

bool dt_proxy_pool_remove(DtProxyPool *pool, int64_t entry_id) {
    if (!pool) return false;
    for (size_t i = 0; i < pool->count; ++i) {
        if (pool->entries[i].id == entry_id) {
            if (i + 1 < pool->count) {
                memmove(&pool->entries[i], &pool->entries[i + 1],
                        (pool->count - i - 1) * sizeof(DtProxyPoolEntry));
            }
            pool->count--;
            if (pool->count > 0) {
                pool->rr_cursor %= pool->count;
            } else {
                pool->rr_cursor = 0;
            }
            return true;
        }
    }
    return false;
}

bool dt_proxy_pool_set_enabled(DtProxyPool *pool, int64_t entry_id, bool enabled) {
    if (!pool) return false;
    for (size_t i = 0; i < pool->count; ++i) {
        if (pool->entries[i].id == entry_id) {
            pool->entries[i].enabled = enabled;
            if (enabled) {
                pool->entries[i].cooldown_until = 0;
            }
            return true;
        }
    }
    return false;
}

static void dt_copy_picked(const DtProxyPoolEntry *e,
                           int64_t *out_entry_id,
                           char *out_url, size_t url_cap,
                           char *out_user, size_t user_cap,
                           char *out_pass, size_t pass_cap) {
    if (out_entry_id) *out_entry_id = e->id;
    if (out_url && url_cap) snprintf(out_url, url_cap, "%s", e->url);
    if (out_user && user_cap) snprintf(out_user, user_cap, "%s", e->user);
    if (out_pass && pass_cap) snprintf(out_pass, pass_cap, "%s", e->pass);
}

bool dt_proxy_pool_pick(DtProxyPool *pool,
                        DtProxyPoolStrategy strategy,
                        int64_t now,
                        int64_t *out_entry_id,
                        char *out_url, size_t url_cap,
                        char *out_user, size_t user_cap,
                        char *out_pass, size_t pass_cap) {
    if (!pool || pool->count == 0 || strategy == DT_PROXY_POOL_OFF) return false;

    /* Pass 1: find an enabled proxy not in cooldown */
    if (strategy == DT_PROXY_POOL_ROUND_ROBIN) {
        size_t start = pool->rr_cursor % pool->count;
        for (size_t step = 0; step < pool->count; ++step) {
            size_t idx = (start + step) % pool->count;
            const DtProxyPoolEntry *e = &pool->entries[idx];
            if (e->enabled && e->cooldown_until <= now) {
                dt_copy_picked(e, out_entry_id, out_url, url_cap,
                               out_user, user_cap, out_pass, pass_cap);
                pool->rr_cursor = (idx + 1) % pool->count;
                return true;
            }
        }
    } else { /* DT_PROXY_POOL_FAILOVER: prefer highest-priority (lowest index) healthy proxy */
        for (size_t i = 0; i < pool->count; ++i) {
            const DtProxyPoolEntry *e = &pool->entries[i];
            if (e->enabled && e->cooldown_until <= now) {
                dt_copy_picked(e, out_entry_id, out_url, url_cap,
                               out_user, user_cap, out_pass, pass_cap);
                return true;
            }
        }
    }

    /* Pass 2: if all enabled proxies are cooling down, pick the one whose cooldown expires earliest */
    const DtProxyPoolEntry *best = NULL;
    for (size_t i = 0; i < pool->count; ++i) {
        const DtProxyPoolEntry *e = &pool->entries[i];
        if (!e->enabled) continue;
        if (!best || e->cooldown_until < best->cooldown_until) {
            best = e;
        }
    }
    if (best) {
        dt_copy_picked(best, out_entry_id, out_url, url_cap,
                       out_user, user_cap, out_pass, pass_cap);
        return true;
    }
    return false;
}

void dt_proxy_pool_report_success(DtProxyPool *pool, int64_t entry_id) {
    if (!pool || entry_id <= 0) return;
    for (size_t i = 0; i < pool->count; ++i) {
        if (pool->entries[i].id == entry_id) {
            pool->entries[i].healthy = true;
            pool->entries[i].fail_count = 0;
            pool->entries[i].cooldown_until = 0;
            return;
        }
    }
}

void dt_proxy_pool_report_failure(DtProxyPool *pool,
                                  int64_t entry_id,
                                  int64_t now,
                                  int64_t cooldown_sec) {
    if (!pool || entry_id <= 0) return;
    for (size_t i = 0; i < pool->count; ++i) {
        if (pool->entries[i].id == entry_id) {
            pool->entries[i].healthy = false;
            pool->entries[i].fail_count++;
            pool->entries[i].cooldown_until = now + (cooldown_sec > 0 ? cooldown_sec : 30);
            return;
        }
    }
}

bool dt_proxy_pool_has_alternative(const DtProxyPool *pool, int64_t exclude_id, int64_t now) {
    if (!pool) return false;
    for (size_t i = 0; i < pool->count; ++i) {
        const DtProxyPoolEntry *e = &pool->entries[i];
        if (e->enabled && e->id != exclude_id && e->cooldown_until <= now) {
            return true;
        }
    }
    return false;
}
