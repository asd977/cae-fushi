add_executable(CAE_BASE launcher.cpp ../res.qrc)
set_target_properties(CAE_BASE PROPERTIES OUTPUT_NAME ElectroCorrCAE)

if(WIN32)
    enable_language(RC)
    configure_file(app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
    target_sources(CAE_BASE PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/app.rc" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/resources/app.ico")
endif()

target_include_directories(CAE_BASE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../core
    ${CMAKE_CURRENT_SOURCE_DIR}/../interfaces
)

target_link_libraries(CAE_BASE PRIVATE
    core
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Gui
)
