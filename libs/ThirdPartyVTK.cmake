include_guard(GLOBAL)

# 你的旧 vtk.pri 里 include 是：
#   $$PWD/vtk_release/include/vtk-9.2
# 当前默认 CAE_VTK_ROOT 是：
#   ${CAE_3RDPARTY_ROOT}/vtk/vtk_release
# 所以这里优先使用：
#   ${CAE_VTK_ROOT}/lib/cmake/vtk-*/VTKConfig.cmake

if(CAE_VTK_DIR AND EXISTS "${CAE_VTK_DIR}/VTKConfig.cmake")
    list(APPEND CMAKE_PREFIX_PATH "${CAE_VTK_DIR}")
elseif(EXISTS "${CAE_VTK_ROOT}/lib/cmake")
    file(GLOB _vtk_config_dirs LIST_DIRECTORIES true "${CAE_VTK_ROOT}/lib/cmake/vtk-*")
    if(_vtk_config_dirs)
        list(SORT _vtk_config_dirs)
        list(REVERSE _vtk_config_dirs)
        list(GET _vtk_config_dirs 0 _vtk_first_config_dir)
        list(APPEND CMAKE_PREFIX_PATH "${_vtk_first_config_dir}")
    endif()
endif()

find_package(VTK CONFIG REQUIRED)

if(NOT VTK_LIBRARIES)
    message(FATAL_ERROR
        "VTK was found, but VTK_LIBRARIES is empty.\n"
        "Please check VTKConfig.cmake under: ${CAE_VTK_ROOT}/lib/cmake/vtk-*\n"
        "Or set CAE_VTK_DIR to the exact folder containing VTKConfig.cmake."
    )
endif()

add_library(CAE::VTK INTERFACE IMPORTED GLOBAL)

set_target_properties(CAE::VTK PROPERTIES
    INTERFACE_LINK_LIBRARIES "${VTK_LIBRARIES}"
    INTERFACE_COMPILE_FEATURES cxx_std_11
)

# VTK 9 渲染模块通常需要 autoinit。
# 用法：
#   target_link_libraries(BaseCAE PRIVATE CAE::VTK)
#   cae_vtk_autoinit(BaseCAE)
function(cae_vtk_autoinit target_name)
    if(NOT TARGET ${target_name})
        message(FATAL_ERROR "cae_vtk_autoinit: target not found: ${target_name}")
    endif()

    if(COMMAND vtk_module_autoinit)
        vtk_module_autoinit(
            TARGETS ${target_name}
            MODULES ${VTK_LIBRARIES}
        )
    endif()
endfunction()
