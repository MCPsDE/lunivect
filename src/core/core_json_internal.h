/*
 * Lunivect Core - Restricted internal C17 RFC 8259 JSON DOM parser & serializer.
 * Promoted from tools/lnvl-ls/lnvl_json.{h,c} (RFC-0023 §2.7).
 * SPDX-License-Identifier: MIT
 *
 * Internal header (src/core/core_json_internal.h): NEVER included in public headers.
 */
#ifndef LUNIVECT_CORE_JSON_INTERNAL_H
#define LUNIVECT_CORE_JSON_INTERNAL_H

#include "lunivect/core.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

LNV_EXTERN_C_BEGIN

#define LNV_JSON_DEFAULT_MAX_BYTES (16u * 1024u * 1024u)
#define LNV_JSON_DEFAULT_MAX_DEPTH 64u
#define LNV_JSON_DEFAULT_MAX_NODES 262144u
#define LNV_JSON_DEFAULT_MAX_ARENA (64u * 1024u * 1024u)

typedef struct LnvJsonLimits {
    size_t   max_bytes;
    uint32_t max_depth;
    uint32_t max_nodes;
    size_t   max_arena;
} LnvJsonLimits;

LNV_INLINE LnvJsonLimits lnv_json_limits_default(void)
{
    LnvJsonLimits l;
    l.max_bytes = LNV_JSON_DEFAULT_MAX_BYTES;
    l.max_depth = LNV_JSON_DEFAULT_MAX_DEPTH;
    l.max_nodes = LNV_JSON_DEFAULT_MAX_NODES;
    l.max_arena = LNV_JSON_DEFAULT_MAX_ARENA;
    return l;
}

typedef enum LnvJsonKind {
    LNV_JSON_NULL = 0,
    LNV_JSON_BOOL,
    LNV_JSON_INT64,
    LNV_JSON_DOUBLE,
    LNV_JSON_STRING,
    LNV_JSON_ARRAY,
    LNV_JSON_OBJECT
} LnvJsonKind;

typedef struct LnvJsonVal LnvJsonVal;

typedef struct LnvJsonMember {
    const char *key;
    uint32_t    key_len;
    LnvJsonVal *val;
} LnvJsonMember;

struct LnvJsonVal {
    LnvJsonKind kind;
    union {
        bool    b;
        int64_t i64;
        double  f64;
        struct {
            const char *data; /* NUL-terminated UTF-8 owned by doc arena */
            uint32_t    len;
        } str;
        struct {
            LnvJsonVal **items;
            uint32_t     count;
        } arr;
        struct {
            LnvJsonMember *members;
            uint32_t       count;
        } obj;
    } u;
};

typedef struct LnvJsonDoc {
    LnvArena    arena;
    LnvJsonVal *root;
    uint32_t    node_count;
} LnvJsonDoc;

/* Parse a complete UTF-8 RFC 8259 JSON document into `out_doc` with configurable `limits`
 * (NULL uses LNV_JSON_DEFAULT_* limits). */
LnvResult lnv_json_parse_ex(const LnvAllocator *alloc, const char *data, size_t len,
                            const LnvJsonLimits *limits, LnvJsonDoc *out_doc);

LnvResult lnv_json_parse(const LnvAllocator *alloc, const char *data, size_t len,
                         LnvJsonDoc *out_doc);

void lnv_json_doc_destroy(LnvJsonDoc *doc);

/* Query & validation helpers (NULL-safe). */
const LnvJsonVal *lnv_json_obj_get(const LnvJsonVal *obj, const char *key);
bool              lnv_json_obj_has_duplicate_keys(const LnvJsonVal *obj);
bool              lnv_json_get_str(const LnvJsonVal *v, const char **out_s, uint32_t *out_len);
bool              lnv_json_str_is_clean_id(const LnvJsonVal *v, size_t max_bytes);
bool              lnv_json_get_i64(const LnvJsonVal *v, int64_t *out_i);
bool              lnv_json_get_u32(const LnvJsonVal *v, uint32_t *out_u);
bool              lnv_json_get_f64(const LnvJsonVal *v, double *out_f);
bool              lnv_json_get_bool(const LnvJsonVal *v, bool *out_b);

/* Serialization helpers on top of LnvStrBuf. */
LnvResult lnv_json_write_str(LnvStrBuf *buf, const char *s, size_t len);
LnvResult lnv_json_write_cstr(LnvStrBuf *buf, const char *s);
LnvResult lnv_json_write_i64(LnvStrBuf *buf, int64_t v);
LnvResult lnv_json_write_u64(LnvStrBuf *buf, uint64_t v);
LnvResult lnv_json_write_f64(LnvStrBuf *buf, double v);

LNV_EXTERN_C_END

#endif /* LUNIVECT_CORE_JSON_INTERNAL_H */
