/*
 * Lunivect Ext::ModelImport - glTF 2.0 (.gltf/.glb) and Wavefront OBJ (+MTL) importer.
 * RFC-0024 §4, ADR-0022.
 * SPDX-License-Identifier: MIT
 */
#ifndef LUNIVECT_EXT_MODEL_IMPORT_H
#define LUNIVECT_EXT_MODEL_IMPORT_H

#include "lunivect/scene3d.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Options for importing 3D models into an LnvScene3D (RFC-0024 §4, ADR-0022).
 * Initialize with lnv_model_import_options_init().
 * Zero limit fields select ADR-0022 §5.1 defaults; values exceeding hard ceilings are rejected.
 * @stability experimental
 */
typedef struct LnvModelImportOptions {
    uint32_t size;                     /* = sizeof(LnvModelImportOptions) */
    bool     allow_external_files;     /* default false; never reads outside `fs` sandbox */
    bool     decode_textures;          /* default true when Lunivect::Image linked */
    bool     generate_missing_normals; /* default true */
    bool     generate_missing_tangents;/* default true when normal map used */
    bool     retain_mesh_cpu_copy;     /* sets LNV_R3D_MESH_RETAIN_CPU_COPY on imported meshes */
    LnvS3dNode parent_node;            /* optional parent in scene; {0} = scene root */

    uint64_t max_file_bytes;           /* default 64 MiB, ceiling 256 MiB */
    uint64_t max_memory_budget_bytes;  /* default 256 MiB, ceiling 512 MiB */
    uint32_t max_vertices;             /* default 4,000,000, ceiling 8,000,000 */
    uint32_t max_indices;              /* default 12,000,000, ceiling 24,000,000 */
    uint32_t max_nodes;                /* default/ceiling 65,536 */
    uint32_t max_depth;                /* default/ceiling 128 */
    uint32_t max_meshes;               /* default/ceiling 16,384 */
    uint32_t max_materials;            /* default/ceiling 4,096 */
    uint32_t max_textures;             /* default/ceiling 4,096 */
} LnvModelImportOptions;

LNV_INLINE LnvModelImportOptions lnv_model_import_options_init(void)
{
#ifdef __cplusplus
    LnvModelImportOptions o = {};
#else
    LnvModelImportOptions o = {0};
#endif
    o.size = (uint32_t)sizeof(LnvModelImportOptions);
    o.decode_textures = true;
    o.generate_missing_normals = true;
    o.generate_missing_tangents = true;
    return o;
}

/**
 * Output statistics populated by model import calls (RFC-0021 §4.2 class-2 output struct).
 * Caller must set `size = sizeof(LnvModelImportStats)` (or use lnv_model_import_stats_init()).
 * @stability experimental
 */
typedef struct LnvModelImportStats {
    uint32_t size; /* = sizeof(LnvModelImportStats) */
    uint32_t nodes_created;
    uint32_t meshes_created;
    uint32_t materials_created;
    uint32_t textures_created;
    uint32_t textures_skipped_no_image;
    uint32_t skins_created;
    uint32_t clips_created;
    uint32_t vertices_total;
    uint32_t triangles_total;
} LnvModelImportStats;

LNV_INLINE LnvModelImportStats lnv_model_import_stats_init(void)
{
#ifdef __cplusplus
    LnvModelImportStats s = {};
#else
    LnvModelImportStats s = {0};
#endif
    s.size = (uint32_t)sizeof(LnvModelImportStats);
    return s;
}

/**
 * Import a glTF 2.0 (.gltf or .glb) asset from memory into `scene`.
 * On any failure, all created scene/GPU resources are rolled back in reverse order.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_INVALID_DATA, LNV_ERR_UNSUPPORTED,
 *         LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_OUT_OF_MEMORY, LNV_ERR_WRONG_THREAD, or GPU/FS error.
 * @ownership Borrows `scene`, `data`, `external_fs`, `opts`; caller owns `*out_asset` within `scene`.
 * @thread owner thread of `scene`
 * @stability experimental
 */
LNV_API LnvResult lnv_model_import_gltf_memory(LnvScene3D *scene, const void *data, size_t byte_len,
                                               const LnvFileSystem *external_fs, const char *base_dir,
                                               const LnvModelImportOptions *opts,
                                               LnvS3dAsset *out_asset, LnvModelImportStats *out_stats);

/**
 * Import a glTF 2.0 (.gltf or .glb) asset from sandboxed `fs` at `path`.
 * @return LNV_OK or import/FS/GPU error; rolls back atomically on failure.
 * @ownership Borrows `scene`, `fs`, `path`, `opts`; caller owns `*out_asset` within `scene`.
 * @thread owner thread of `scene`
 * @stability experimental
 */
LNV_API LnvResult lnv_model_import_gltf_fs(LnvScene3D *scene, const LnvFileSystem *fs, const char *path,
                                           const LnvModelImportOptions *opts,
                                           LnvS3dAsset *out_asset, LnvModelImportStats *out_stats);

/**
 * Import a Wavefront OBJ (+ optional MTL) asset from memory into `scene`.
 * @return LNV_OK or import/FS/GPU error; rolls back atomically on failure.
 * @ownership Borrows `scene`, `data`, `external_fs`, `opts`; caller owns `*out_asset` within `scene`.
 * @thread owner thread of `scene`
 * @stability experimental
 */
LNV_API LnvResult lnv_model_import_obj_memory(LnvScene3D *scene, const void *data, size_t byte_len,
                                              const LnvFileSystem *external_fs, const char *base_dir,
                                              const LnvModelImportOptions *opts,
                                              LnvS3dAsset *out_asset, LnvModelImportStats *out_stats);

/**
 * Import a Wavefront OBJ (+ optional MTL) asset from sandboxed `fs` at `path`.
 * @return LNV_OK or import/FS/GPU error; rolls back atomically on failure.
 * @ownership Borrows `scene`, `fs`, `path`, `opts`; caller owns `*out_asset` within `scene`.
 * @thread owner thread of `scene`
 * @stability experimental
 */
LNV_API LnvResult lnv_model_import_obj_fs(LnvScene3D *scene, const LnvFileSystem *fs, const char *path,
                                          const LnvModelImportOptions *opts,
                                          LnvS3dAsset *out_asset, LnvModelImportStats *out_stats);

/**
 * Auto-detect 3D model format (GLB magic, JSON glTF, or Wavefront OBJ) from `fs` at `path` and import.
 * @return LNV_OK or import/FS/GPU error; rolls back atomically on failure.
 * @ownership Borrows `scene`, `fs`, `path`, `opts`; caller owns `*out_asset` within `scene`.
 * @thread owner thread of `scene`
 * @stability experimental
 */
LNV_API LnvResult lnv_model_import_fs(LnvScene3D *scene, const LnvFileSystem *fs, const char *path,
                                      const LnvModelImportOptions *opts,
                                      LnvS3dAsset *out_asset, LnvModelImportStats *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* LUNIVECT_EXT_MODEL_IMPORT_H */
