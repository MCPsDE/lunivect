# Lunivect::Ext::ModelImport - glTF 2.0 (cgltf) and Wavefront OBJ (+MTL) importer (T6-S3D-01, ADR-0022, RFC-0024 §4)
# SPDX-License-Identifier: MIT

set(LNV_MODEL_IMPORT_SOURCES
    mi_common.c
    mi_gltf.c
    mi_obj.c)
list(TRANSFORM LNV_MODEL_IMPORT_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
set(LNV_MODEL_IMPORT_SOURCES ${LNV_MODEL_IMPORT_SOURCES} PARENT_SCOPE) # also compiled into liblunivect

function(lnv_model_import_setup target)
    target_compile_definitions(${target} PUBLIC LNV_HAS_MODEL_IMPORT=1)
    target_link_libraries(${target} PRIVATE $<BUILD_INTERFACE:lnv_cgltf>)
    if(LNV_ENABLE_IMAGE)
        target_compile_definitions(${target} PRIVATE LNV_MODEL_IMPORT_HAS_IMAGE=1)
    endif()
    if(NOT WIN32 AND NOT APPLE)
        target_link_libraries(${target} PRIVATE m)
    endif()
endfunction()

add_library(lunivect_ext_model_import STATIC ${LNV_MODEL_IMPORT_SOURCES})
add_library(Lunivect::Ext::ModelImport ALIAS lunivect_ext_model_import)
set_target_properties(lunivect_ext_model_import PROPERTIES
    EXPORT_NAME ExtModelImport
    OUTPUT_NAME lunivect_ext_model_import)
target_link_libraries(lunivect_ext_model_import PUBLIC Lunivect::Scene3D)
if(LNV_ENABLE_IMAGE)
    target_link_libraries(lunivect_ext_model_import PRIVATE Lunivect::Image)
endif()
lnv_model_import_setup(lunivect_ext_model_import)
lnv_apply_defaults(lunivect_ext_model_import)

install(TARGETS lunivect_ext_model_import EXPORT LunivectTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
