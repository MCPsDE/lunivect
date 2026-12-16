/*
 * lnvl-ls - Thin compatibility alias over Core's internal JSON parser (RFC-0023 §2.7).
 * SPDX-License-Identifier: MIT
 */
#ifndef LNVL_LS_JSON_H
#define LNVL_LS_JSON_H

#include "../../src/core/core_json_internal.h"

#define LNVL_JSON_MAX_BYTES LNV_JSON_DEFAULT_MAX_BYTES
#define LNVL_JSON_MAX_DEPTH LNV_JSON_DEFAULT_MAX_DEPTH
#define LNVL_JSON_MAX_NODES LNV_JSON_DEFAULT_MAX_NODES
#define LNVL_JSON_MAX_ARENA LNV_JSON_DEFAULT_MAX_ARENA

#define LNVL_JSON_NULL   LNV_JSON_NULL
#define LNVL_JSON_BOOL   LNV_JSON_BOOL
#define LNVL_JSON_INT64  LNV_JSON_INT64
#define LNVL_JSON_DOUBLE LNV_JSON_DOUBLE
#define LNVL_JSON_STRING LNV_JSON_STRING
#define LNVL_JSON_ARRAY  LNV_JSON_ARRAY
#define LNVL_JSON_OBJECT LNV_JSON_OBJECT

typedef LnvJsonKind   LnvlJsonKind;
typedef LnvJsonVal    LnvlJsonVal;
typedef LnvJsonMember LnvlJsonMember;
typedef LnvJsonDoc    LnvlJsonDoc;

#define lnvl_json_parse       lnv_json_parse
#define lnvl_json_doc_destroy lnv_json_doc_destroy
#define lnvl_json_obj_get     lnv_json_obj_get
#define lnvl_json_get_str     lnv_json_get_str
#define lnvl_json_get_i64     lnv_json_get_i64
#define lnvl_json_get_u32     lnv_json_get_u32
#define lnvl_json_get_bool    lnv_json_get_bool
#define lnvl_json_write_str   lnv_json_write_str
#define lnvl_json_write_cstr  lnv_json_write_cstr
#define lnvl_json_write_i64   lnv_json_write_i64
#define lnvl_json_write_u64   lnv_json_write_u64

#endif /* LNVL_LS_JSON_H */
