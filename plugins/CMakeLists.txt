set(PLUGIN_DIRS
    Base_UiFrame
    Base_Output
    Base_ProjectManager
    Base_Visualization
    Base_PostProcessing
    Base_Mesh
    Base_GlobalParameter
    Base_MaterialManager
    Base_PhysicalField
    Base_Slover
)

function(add_base_plugin plugin_dir)
    set(dir "${CMAKE_CURRENT_SOURCE_DIR}/${plugin_dir}")

    file(GLOB_RECURSE plugin_headers CONFIGURE_DEPENDS
        "${dir}/*.h"
        "${dir}/*.hpp"
    )

    file(GLOB_RECURSE plugin_sources CONFIGURE_DEPENDS
        "${dir}/*.cpp"
        "${dir}/*.cxx"
        "${dir}/*.cc"
    )

    file(GLOB_RECURSE plugin_forms CONFIGURE_DEPENDS
        "${dir}/*.ui"
    )

    file(GLOB_RECURSE plugin_resources CONFIGURE_DEPENDS
        "${dir}/*.qrc"
    )

    # ============================================================
    # 排除 Qt/qmake 生成文件、CMake 生成文件、备份文件
    # ============================================================
    foreach(_list_name
        plugin_headers
        plugin_sources
        plugin_forms
        plugin_resources
    )
        list(FILTER ${_list_name} EXCLUDE REGEX ".*/moc_.*")
        list(FILTER ${_list_name} EXCLUDE REGEX ".*/mocs_.*")
        list(FILTER ${_list_name} EXCLUDE REGEX ".*/qrc_.*\\.cpp$")
        list(FILTER ${_list_name} EXCLUDE REGEX ".*/ui_.*\\.h$")
        list(FILTER ${_list_name} EXCLUDE REGEX ".*/moc_predefs\\.h$")

        # Tool-local dependency trees and generated build directories are not
        # plugin sources. In particular, scanning the vendored Boost tree used
        # by standalone SMESH can inflate build.ninja by several gigabytes and
        # make every CMake regeneration take minutes.
        list(FILTER ${_list_name} EXCLUDE REGEX ".*/tools/.*/(_deps|build|CMakeFiles)/.*")

        # 排除类似 GridEditingWidget-2.h / xxx-1.cpp 这种备份文件
        list(FILTER ${_list_name} EXCLUDE REGEX ".*/[^/\\\\]+-[0-9]+\\.(h|hpp|cpp|cxx|cc|ui|qrc)$")

        # 排除常见备份文件
        list(FILTER ${_list_name} EXCLUDE REGEX ".*\\.bak$")
        list(FILTER ${_list_name} EXCLUDE REGEX ".*\\.orig$")
        list(FILTER ${_list_name} EXCLUDE REGEX ".*\\.tmp$")
    endforeach()

    # Base_Mesh ships meshing backends as separate helper executables. Their
    # entry points must not be compiled into the plugin DLL by the recursive
    # source glob.
    if(plugin_dir STREQUAL "Base_Mesh")
        list(FILTER plugin_sources EXCLUDE REGEX
            ".*/tools/(SMESHBridge|SMESHNetgenRunner|robust_polycube_.*)\\.cpp$")
    endif()

    if(NOT plugin_sources AND NOT plugin_headers AND NOT plugin_forms AND NOT plugin_resources)
        message(STATUS "Skipping ${plugin_dir}: no source files found")
        return()
    endif()

    set(plugin_all_sources
        ${plugin_headers}
        ${plugin_sources}
        ${plugin_forms}
        ${plugin_resources}
    )

    add_library(${plugin_dir} SHARED
        ${plugin_all_sources}
    )

    # ============================================================
    # 自动把插件内部所有源码/头文件所在目录加入 include
    # 解决 ProjectInfoWidget.h 这种子目录头文件找不到的问题
    # ============================================================
    set(plugin_include_dirs
        ${dir}
        ${CMAKE_SOURCE_DIR}/core
        ${CMAKE_SOURCE_DIR}/interfaces
    )

    foreach(_file IN LISTS plugin_headers plugin_sources plugin_forms)
        get_filename_component(_file_dir "${_file}" DIRECTORY)
        list(APPEND plugin_include_dirs "${_file_dir}")
    endforeach()

    list(REMOVE_DUPLICATES plugin_include_dirs)

    target_include_directories(${plugin_dir}
        PRIVATE
            ${plugin_include_dirs}
    )

    target_link_libraries(${plugin_dir}
        PRIVATE
            core

            Qt${QT_VERSION_MAJOR}::Core
            Qt${QT_VERSION_MAJOR}::Gui
            Qt${QT_VERSION_MAJOR}::Widgets
            Qt${QT_VERSION_MAJOR}::PrintSupport

            CAE::Gmsh
            CAE::OCC
            CAE::DockingWidget
            CAE::SARibbon
            CAE::VTK
    )

    if(TARGET Qt${QT_VERSION_MAJOR}::Xml)
        target_link_libraries(${plugin_dir}
            PRIVATE
                Qt${QT_VERSION_MAJOR}::Xml
        )
    endif()

    if(TARGET Qt${QT_VERSION_MAJOR}::Charts)
        target_link_libraries(${plugin_dir}
            PRIVATE
                Qt${QT_VERSION_MAJOR}::Charts
        )
    endif()

    if(TARGET Qt${QT_VERSION_MAJOR}::OpenGLWidgets)
        target_link_libraries(${plugin_dir}
            PRIVATE
                Qt${QT_VERSION_MAJOR}::OpenGLWidgets
        )
    endif()

    if(MSVC)
        target_compile_options(${plugin_dir}
            PRIVATE
                /utf-8
        )
    endif()

    if(COMMAND cae_vtk_autoinit)
        cae_vtk_autoinit(${plugin_dir})
    endif()

    set_target_properties(${plugin_dir} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CAE_PLUGIN_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${CAE_PLUGIN_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${CAE_LIB_DIR}"

        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CAE_PLUGIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CAE_PLUGIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CAE_PLUGIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CAE_PLUGIN_DIR}"

        LIBRARY_OUTPUT_DIRECTORY_DEBUG "${CAE_PLUGIN_DIR}"
        LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CAE_PLUGIN_DIR}"
        LIBRARY_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CAE_PLUGIN_DIR}"
        LIBRARY_OUTPUT_DIRECTORY_MINSIZEREL "${CAE_PLUGIN_DIR}"

        ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CAE_LIB_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CAE_LIB_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CAE_LIB_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY_MINSIZEREL "${CAE_LIB_DIR}"
    )
endfunction()

# Base_PostProcessing 绘图（计算曲线/动画）依赖 Qt Charts。
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Charts)

foreach(plugin IN LISTS PLUGIN_DIRS)
    add_base_plugin(${plugin})
endforeach()

if(TARGET Base_Slover)
    target_link_libraries(Base_Slover PRIVATE CAE::MFEM)
endif()

# Base_Mesh is created by add_base_plugin(), so enable the retained SMESH
# helper backend only after all generic plugin targets exist.
include("${CMAKE_CURRENT_SOURCE_DIR}/Base_Mesh/cmake/SMESHBackend.cmake")
cae_enable_smesh_backend(Base_Mesh)
cae_deploy_gmsh_runtime(Base_Mesh)
cae_deploy_occ_runtime(Base_Mesh)

add_subdirectory(Base_Geometry)
