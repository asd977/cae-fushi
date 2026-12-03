include_guard(GLOBAL)

if(NOT EXISTS "${CAE_SARIBBON_ROOT}/release/include" AND NOT EXISTS "${CAE_SARIBBON_ROOT}/include")
    message(FATAL_ERROR "SARibbon include directory not found under: ${CAE_SARIBBON_ROOT}")
endif()
if(EXISTS "${CAE_SARIBBON_ROOT}/include")
    set(_cae_saribbon_include "${CAE_SARIBBON_ROOT}/include")
else()
    set(_cae_saribbon_include "${CAE_SARIBBON_ROOT}/release/include")
endif()
if(NOT EXISTS "${_cae_saribbon_include}/SARibbonBar.h" AND
   EXISTS "${_cae_saribbon_include}/SARibbonBar/SARibbonBar.h")
    set(_cae_saribbon_include "${_cae_saribbon_include}/SARibbonBar")
endif()

find_library(CAE_SARIBBON_DEBUG_LIBRARY
    NAMES SARibbonBard
    PATHS "${CAE_SARIBBON_ROOT}/debug/lib" "${CAE_SARIBBON_ROOT}/lib"
    NO_DEFAULT_PATH
)

find_library(CAE_SARIBBON_RELEASE_LIBRARY
    NAMES SARibbonBar
    PATHS "${CAE_SARIBBON_ROOT}/release/lib" "${CAE_SARIBBON_ROOT}/lib"
    NO_DEFAULT_PATH
)

if(NOT CAE_SARIBBON_DEBUG_LIBRARY AND NOT WIN32)
    set(CAE_SARIBBON_DEBUG_LIBRARY "${CAE_SARIBBON_RELEASE_LIBRARY}")
endif()
if(NOT CAE_SARIBBON_DEBUG_LIBRARY)
    message(FATAL_ERROR "SARibbon debug library not found under: ${CAE_SARIBBON_ROOT}/debug/lib")
endif()

if(NOT CAE_SARIBBON_RELEASE_LIBRARY)
    message(FATAL_ERROR "SARibbon release library not found under: ${CAE_SARIBBON_ROOT}/release/lib")
endif()

add_library(CAE::SARibbon INTERFACE IMPORTED GLOBAL)

set_target_properties(CAE::SARibbon PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${_cae_saribbon_include}"
    INTERFACE_LINK_LIBRARIES "$<$<CONFIG:Debug>:${CAE_SARIBBON_DEBUG_LIBRARY}>;$<$<NOT:$<CONFIG:Debug>>:${CAE_SARIBBON_RELEASE_LIBRARY}>"
    INTERFACE_COMPILE_DEFINITIONS "$<$<CONFIG:Debug>:_DEBUG>"
    INTERFACE_COMPILE_FEATURES cxx_std_11
)
