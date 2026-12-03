# MSVC diagnostics are emitted in the active Windows console code page. Do not
# decode and re-encode them through CMake's UTF-8 string representation: VS2022
# may display the resulting bytes as mojibake in the Build output pane. Keep
# compiler output byte-for-byte (ENCODING NONE), while still normalizing the
# /showIncludes marker to ASCII for Ninja dependency tracking. VSLANG=1033 is
# useful when the English compiler resources are installed, but the raw-byte
# path also works on localized-only VS installations.
set(_arguments)
set(_after_separator FALSE)
math(EXPR _last "${CMAKE_ARGC} - 1")
foreach(_index RANGE 0 ${_last})
    if(_after_separator)
        string(REPLACE ";" "\\;" _argument "${CMAKE_ARGV${_index}}")
        # CMake lists cannot represent an element ending in a backslash: it
        # escapes the following separator. MSVC accepts / in output paths.
        if(_argument MATCHES "^/[Ff][odpe].*\\\\$")
            string(REGEX REPLACE "\\\\$" "/" _argument "${_argument}")
        endif()
        list(APPEND _arguments "${_argument}")
    elseif(CMAKE_ARGV${_index} STREQUAL "--")
        set(_after_separator TRUE)
    endif()
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "VSLANG=1033" ${_arguments}
    RESULT_VARIABLE _status OUTPUT_VARIABLE _output ERROR_VARIABLE _error ENCODING NONE)
foreach(_stream _output _error)
    string(REGEX REPLACE "(^|[\r\n])[^:\r\n]+: [^:\r\n]+: +([A-Za-z]:[^\r\n]*)"
        "\\1Note: including file: \\2" ${_stream} "${${_stream}}")
    if(NOT "${${_stream}}" STREQUAL "")
        message("${${_stream}}")
    endif()
endforeach()
if(NOT _status EQUAL 0)
    message(FATAL_ERROR "MSVC compiler exited with ${_status}")
endif()
