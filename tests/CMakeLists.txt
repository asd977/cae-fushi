add_executable(corrosion_tests
    corrosion_tests.cpp
    "${CMAKE_SOURCE_DIR}/plugins/Base_MaterialManager/PolarizationAnalyzer.cpp"
    "${CMAKE_SOURCE_DIR}/plugins/Base_MaterialManager/ThinFilmAnalyzer.cpp"
    "${CMAKE_SOURCE_DIR}/plugins/Base_Slover/MfemCorrosionSolver.cpp"
)

target_include_directories(corrosion_tests PRIVATE
    "${CMAKE_SOURCE_DIR}/interfaces"
    "${CMAKE_SOURCE_DIR}/plugins/Base_MaterialManager"
    "${CMAKE_SOURCE_DIR}/plugins/Base_Slover"
)

target_link_libraries(corrosion_tests PRIVATE
    Qt${QT_VERSION_MAJOR}::Core
    CAE::MFEM
    CAE::VTK
)

cae_vtk_autoinit(corrosion_tests)

target_compile_definitions(corrosion_tests PRIVATE
    ELECTROCORR_RESOURCES_DIR="${CMAKE_SOURCE_DIR}/resources/corrosion"
)

if(TARGET copy_corrosion_resources)
    add_dependencies(corrosion_tests copy_corrosion_resources)
endif()

enable_testing()
add_test(NAME corrosion_tests COMMAND corrosion_tests)

add_executable(generate_demo_project
    generate_demo_project.cpp
    "${CMAKE_SOURCE_DIR}/plugins/Base_MaterialManager/CorrosionMaterialStore.cpp"
    "${CMAKE_SOURCE_DIR}/plugins/Base_MaterialManager/PolarizationAnalyzer.cpp"
    "${CMAKE_SOURCE_DIR}/plugins/Base_MaterialManager/ThinFilmAnalyzer.cpp"
    "${CMAKE_SOURCE_DIR}/plugins/Base_Slover/MfemCorrosionSolver.cpp"
)

target_include_directories(generate_demo_project PRIVATE
    "${CMAKE_SOURCE_DIR}/interfaces"
    "${CMAKE_SOURCE_DIR}/plugins/Base_MaterialManager"
    "${CMAKE_SOURCE_DIR}/plugins/Base_Slover"
)

target_link_libraries(generate_demo_project PRIVATE
    Qt${QT_VERSION_MAJOR}::Core
    CAE::MFEM
    CAE::VTK
)

cae_vtk_autoinit(generate_demo_project)

target_compile_definitions(generate_demo_project PRIVATE
    ELECTROCORR_RESOURCES_DIR="${CMAKE_SOURCE_DIR}/resources/corrosion"
)

if(TARGET copy_corrosion_resources)
    add_dependencies(generate_demo_project copy_corrosion_resources)
endif()
