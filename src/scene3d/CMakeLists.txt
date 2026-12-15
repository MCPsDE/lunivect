# Lunivect::Scene3D - 3D scene graph, skeletal skinning, 3D animation clips (T6-S3D-01, RFC-0024)
# SPDX-License-Identifier: MIT

set(LNV_SCENE3D_SOURCES
    scene3d.c
    s3d_anim.c)
list(TRANSFORM LNV_SCENE3D_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
set(LNV_SCENE3D_SOURCES ${LNV_SCENE3D_SOURCES} PARENT_SCOPE) # also compiled into liblunivect (LNV_BUILD_SHARED)

function(lnv_scene3d_setup target)
    target_compile_definitions(${target} PUBLIC LNV_HAS_SCENE3D=1)
    if(NOT WIN32 AND NOT APPLE)
        target_link_libraries(${target} PRIVATE m)
    endif()
endfunction()

add_library(lunivect_scene3d STATIC ${LNV_SCENE3D_SOURCES})
add_library(Lunivect::Scene3D ALIAS lunivect_scene3d)
set_target_properties(lunivect_scene3d PROPERTIES EXPORT_NAME Scene3D OUTPUT_NAME lunivect_scene3d)
target_link_libraries(lunivect_scene3d PUBLIC Lunivect::Render3D Lunivect::Animation)
lnv_scene3d_setup(lunivect_scene3d)
lnv_apply_defaults(lunivect_scene3d)

install(TARGETS lunivect_scene3d EXPORT LunivectTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
