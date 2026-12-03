include_guard(GLOBAL)

set(_cae_docking_include "${CAE_DOCKING_ROOT}/include")
if(NOT EXISTS "${_cae_docking_include}/DockManager.h" AND
   EXISTS "${_cae_docking_include}/ads/DockManager.h")
    set(_cae_docking_include "${_cae_docking_include}/ads")
endif()
if(NOT EXISTS "${_cae_docking_include}")
    message(FATAL_ERROR "DockingWidget include directory not found: ${CAE_DOCKING_ROOT}/include")
endif()

find_library(CAE_DOCKING_DEBUG_LIBRARY
    NAMES qtadvanceddockingd qtadvanceddocking qt6advanceddocking
    PATHS "${CAE_DOCKING_ROOT}/debug" "${CAE_DOCKING_ROOT}/debug/lib"
    NO_DEFAULT_PATH
)

find_library(CAE_DOCKING_RELEASE_LIBRARY
    NAMES qtadvanceddocking qt6advanceddocking
    PATHS "${CAE_DOCKING_ROOT}/release" "${CAE_DOCKING_ROOT}/release/lib"
    NO_DEFAULT_PATH
)

if(NOT CAE_DOCKING_DEBUG_LIBRARY AND NOT WIN32)
    set(CAE_DOCKING_DEBUG_LIBRARY "${CAE_DOCKING_RELEASE_LIBRARY}")
endif()
if(NOT CAE_DOCKING_DEBUG_LIBRARY)
    message(FATAL_ERROR "DockingWidget debug library not found under: ${CAE_DOCKING_ROOT}/debug")
endif()

if(NOT CAE_DOCKING_RELEASE_LIBRARY)
    message(FATAL_ERROR "DockingWidget release library not found under: ${CAE_DOCKING_ROOT}/release")
endif()

add_library(CAE::DockingWidget INTERFACE IMPORTED GLOBAL)

set_target_properties(CAE::DockingWidget PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${_cae_docking_include}"
    INTERFACE_LINK_LIBRARIES "$<$<CONFIG:Debug>:${CAE_DOCKING_DEBUG_LIBRARY}>;$<$<NOT:$<CONFIG:Debug>>:${CAE_DOCKING_RELEASE_LIBRARY}>"
    INTERFACE_COMPILE_DEFINITIONS "$<$<CONFIG:Debug>:_DEBUG>"
    INTERFACE_COMPILE_FEATURES cxx_std_11
)
