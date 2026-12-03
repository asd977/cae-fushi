file(GLOB_RECURSE CORE_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/core/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/core/*.hpp"
)

file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cxx"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc"
)

# 不要把 Qt 自动生成文件当成源码编译
list(FILTER CORE_HEADERS EXCLUDE REGEX ".*/moc_.*\\.h$")
list(FILTER CORE_HEADERS EXCLUDE REGEX ".*/moc_predefs\\.h$")
list(FILTER CORE_HEADERS EXCLUDE REGEX ".*/ui_.*\\.h$")

list(FILTER CORE_SOURCES EXCLUDE REGEX ".*/moc_.*\\.cpp$")
list(FILTER CORE_SOURCES EXCLUDE REGEX ".*/mocs_.*\\.cpp$")
list(FILTER CORE_SOURCES EXCLUDE REGEX ".*/qrc_.*\\.cpp$")
list(FILTER CORE_SOURCES EXCLUDE REGEX ".*/ui_.*\\.cpp$")

add_library(core SHARED
    ${CORE_HEADERS}
    ${CORE_SOURCES}
)

target_compile_definitions(core
    PRIVATE
        CORE_LIB
)

target_include_directories(core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/include/core
        ${CMAKE_CURRENT_SOURCE_DIR}/../interfaces
)

target_link_libraries(core
    PUBLIC
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Gui
        Qt${QT_VERSION_MAJOR}::Widgets
        CAE::VTK
)

if(TARGET Qt${QT_VERSION_MAJOR}::OpenGLWidgets)
    target_link_libraries(core
        PUBLIC
            Qt${QT_VERSION_MAJOR}::OpenGLWidgets
    )
endif()

if(COMMAND cae_vtk_autoinit)
    cae_vtk_autoinit(core)
endif()

set_target_properties(core PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CAE_RUNTIME_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${CAE_RUNTIME_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY "${CAE_LIB_DIR}"
)
