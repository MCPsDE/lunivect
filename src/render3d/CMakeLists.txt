# Lunivect::Render3D - 3D meshes, cameras, reverse-Z, MSAA, PBR lighting, IBL, CSM shadows (T6-R3D-01, RFC-0024)
# SPDX-License-Identifier: MIT

set(LNV_RENDER3D_SOURCES
    r3d_math.c
    r3d_core.c
    r3d_mesh_mat.c
    r3d_ibl_csm.c
    r3d_post_particles.c
    r3d_frame.c)
list(TRANSFORM LNV_RENDER3D_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
set(LNV_RENDER3D_SOURCES ${LNV_RENDER3D_SOURCES} PARENT_SCOPE) # also compiled into liblunivect (LNV_BUILD_SHARED)

function(lnv_render3d_setup target)
    target_compile_definitions(${target} PUBLIC LNV_HAS_RENDER3D=1)
    if(NOT WIN32 AND NOT APPLE)
        target_link_libraries(${target} PRIVATE m)
    endif()
endfunction()

add_library(lunivect_render3d STATIC ${LNV_RENDER3D_SOURCES})
add_library(Lunivect::Render3D ALIAS lunivect_render3d)
set_target_properties(lunivect_render3d PROPERTIES EXPORT_NAME Render3D OUTPUT_NAME lunivect_render3d)
target_link_libraries(lunivect_render3d PUBLIC Lunivect::GPU)
lnv_render3d_setup(lunivect_render3d)
lnv_apply_defaults(lunivect_render3d)

install(TARGETS lunivect_render3d EXPORT LunivectTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
