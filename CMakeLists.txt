cmake_minimum_required(VERSION 3.16)

project(ElectroCorrCAE LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

if(MSVC)
    add_compile_options(/utf-8)
endif()

if(UNIX AND NOT APPLE)
    # Let build-tree RPATHs cover transitive OCCT/VTK/SMESH dependencies.
    add_link_options(-Wl,--disable-new-dtags)
    # A packaged Linux build must not point back to this machine's source or
    # build directories. The application and its plugins are deployed as a
    # relocatable directory, with bundled shared libraries beside them.
    set(CMAKE_BUILD_RPATH "\$ORIGIN;\$ORIGIN/..")
    set(CMAKE_BUILD_RPATH_USE_ORIGIN TRUE)
    set(CMAKE_INSTALL_RPATH "\$ORIGIN;\$ORIGIN/..")
    set(CMAKE_INSTALL_RPATH_USE_LINK_PATH FALSE)
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/MsvcNinjaDependencies.cmake")

# Application, core and third-party runtimes share the build root. Plugins
# remain in plugins/ for the application's existing discovery mechanism.
set(CAE_RUNTIME_DIR "${CMAKE_BINARY_DIR}")
set(CAE_PLUGIN_DIR "${CMAKE_BINARY_DIR}/plugins")
set(CAE_LIB_DIR "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CAE_RUNTIME_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CAE_RUNTIME_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CAE_LIB_DIR}")
foreach(_config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_config} "${CAE_RUNTIME_DIR}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_config} "${CAE_RUNTIME_DIR}")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_config} "${CAE_LIB_DIR}")
endforeach()

if(WIN32)
    set(_cae_default_3rdparty_root "${CMAKE_CURRENT_SOURCE_DIR}/libs")
else()
    set(_cae_default_3rdparty_root "${CMAKE_CURRENT_SOURCE_DIR}/libs-linux")
endif()
set(CAE_3RDPARTY_ROOT "${_cae_default_3rdparty_root}" CACHE PATH
    "Root folder of third-party libraries")
set(CAE_QT_ROOT "" CACHE PATH "Qt installation root")
if(CAE_QT_ROOT AND EXISTS "${CAE_QT_ROOT}")
    list(PREPEND CMAKE_PREFIX_PATH "${CAE_QT_ROOT}")
endif()

find_package(QT NAMES Qt6 REQUIRED COMPONENTS Core Widgets Gui PrintSupport)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Widgets Gui PrintSupport)
find_package(Qt${QT_VERSION_MAJOR} QUIET COMPONENTS Xml Charts OpenGLWidgets)

# Geometry and both mesh SDKs use the same validated OCCT package.
set(CAE_OCC_ROOT "${CAE_3RDPARTY_ROOT}/OCC-7.9.3" CACHE PATH "OpenCASCADE root")
if(CAE_OCC_ROOT STREQUAL "${CAE_3RDPARTY_ROOT}/OCC")
    set(CAE_OCC_ROOT "${CAE_3RDPARTY_ROOT}/OCC-7.9.3" CACHE PATH "OpenCASCADE root" FORCE)
endif()
set(CAE_DOCKING_ROOT "${CAE_3RDPARTY_ROOT}/Qt6-AdvancedDock" CACHE PATH
    "Qt Advanced Docking root")
set(CAE_SARIBBON_ROOT "${CAE_3RDPARTY_ROOT}/SARibbon-qt6" CACHE PATH "SARibbon root")
set(CAE_VTK_ROOT "${CAE_3RDPARTY_ROOT}/vtk/vtk_release" CACHE PATH "VTK release install root")
set(CAE_VTK_DIR "" CACHE PATH "Optional path containing VTKConfig.cmake")

message(STATUS "CAE_3RDPARTY_ROOT = ${CAE_3RDPARTY_ROOT}")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/OccSdk.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/GmshSdk.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/libs/ThirdPartyDockingWidget.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/libs/ThirdPartySARibbon.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/libs/ThirdPartyVTK.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/libs/ThirdPartyMFEM.cmake")

add_subdirectory(core)
add_subdirectory(plugins)
add_subdirectory(launcher)

# CAE_BASE discovers plugins beside the executable at runtime. Make the
# executable target pull those shared libraries into a target-specific build
# as well as the default ALL build.
set(CAE_RUNTIME_PLUGIN_TARGETS
    Base_UiFrame
    Base_Output
    Base_ProjectManager
    Base_Visualization
    Base_PostProcessing
    Base_Mesh
    Base_GlobalParameter
    Base_Geometry
    Base_MaterialManager
    Base_PhysicalField
    Base_Slover
    CAE_SMESHBridge
)
foreach(_plugin_target IN LISTS CAE_RUNTIME_PLUGIN_TARGETS)
    if(TARGET ${_plugin_target})
        add_dependencies(CAE_BASE ${_plugin_target})
    endif()
endforeach()

set(CORROSION_RESOURCES_SRC "${CMAKE_CURRENT_SOURCE_DIR}/resources/corrosion")
set(CORROSION_RESOURCES_DST "${CAE_RUNTIME_DIR}/corrosion-resources")
set(MFEM_DLL_SRC "${CAE_MFEM_ROOT}/mfem.dll")
set(MFEM_DLL_DST "${CAE_RUNTIME_DIR}/mfem.dll")
add_custom_target(copy_corrosion_resources ALL
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CORROSION_RESOURCES_SRC}" "${CORROSION_RESOURCES_DST}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${MFEM_DLL_SRC}" "${MFEM_DLL_DST}"
    COMMENT "Deploy corrosion resources and mfem.dll"
    VERBATIM
)
add_dependencies(CAE_BASE copy_corrosion_resources)

option(BUILD_CORROSION_TESTS "Build corrosion unit and integration tests" ON)
if(BUILD_CORROSION_TESTS)
    add_subdirectory(tests)
endif()

# ------------------------------------------------------------
# Install the runtime dependencies beside the existing build artifacts.
# Application/plugin targets already have their final build-tree locations;
# registering install(TARGETS) would create a second set of VS launch entries.
# ------------------------------------------------------------
unset(CAE_ENABLE_INSTALL CACHE)
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}" CACHE PATH
        "Runtime dependency deployment directory" FORCE)
endif()

function(cae_install_runtime_dir runtime_dir)
    if(WIN32)
        file(GLOB _runtime_files LIST_DIRECTORIES false "${runtime_dir}/*.dll")
    elseif(UNIX)
        file(GLOB _runtime_files LIST_DIRECTORIES false
            "${runtime_dir}/*.so" "${runtime_dir}/*.so.*" "${runtime_dir}/*.dylib")
    endif()
    if(_runtime_files)
        install(FILES ${_runtime_files} DESTINATION ".")
    endif()
endfunction()

if(WIN32)
    cae_install_runtime_dir("${CAE_OCC_ROOT}/bin")
    cae_install_runtime_dir("${CAE_VTK_ROOT}/bin")
    install(FILES "${CAE_MFEM_ROOT}/mfem.dll" DESTINATION ".")
else()
    cae_install_runtime_dir("${CAE_OCC_ROOT}/lib")
    cae_install_runtime_dir("${CAE_OCC_ROOT}/lib64")
    cae_install_runtime_dir("${CAE_VTK_ROOT}/lib")
endif()
cae_install_runtime_dir("${CAE_GMSH_ROOT}/lib")

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_cae_docking_library "${CAE_DOCKING_DEBUG_LIBRARY}")
    set(_cae_saribbon_library "${CAE_SARIBBON_DEBUG_LIBRARY}")
else()
    set(_cae_docking_library "${CAE_DOCKING_RELEASE_LIBRARY}")
    set(_cae_saribbon_library "${CAE_SARIBBON_RELEASE_LIBRARY}")
endif()
get_filename_component(_cae_docking_runtime_dir "${_cae_docking_library}" DIRECTORY)
get_filename_component(_cae_saribbon_runtime_dir "${_cae_saribbon_library}" DIRECTORY)
cae_install_runtime_dir("${_cae_docking_runtime_dir}")
cae_install_runtime_dir("${_cae_saribbon_runtime_dir}")

if(CAE_ENABLE_SMESH_BACKEND)
    if(WIN32)
        cae_install_runtime_dir("${CAE_SMESH_ROOT}/bin")
        cae_install_runtime_dir("${CAE_SMESH_BOOST_ROOT}/stage/lib")
        cae_install_runtime_dir("${CAE_SMESH_PTHREAD_ROOT}/Library/bin")
    else()
        cae_install_runtime_dir("${CAE_SMESH_ROOT}/lib")
        cae_install_runtime_dir("${CAE_3RDPARTY_ROOT}/boost_1_84_0/lib")
    endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(CAE_BUNDLE_QT_LINUX "Bundle the Linux desktop runtime on install" ON)
    if(CAE_BUNDLE_QT_LINUX)
        get_target_property(_cae_qt_core Qt${QT_VERSION_MAJOR}::Core IMPORTED_LOCATION_RELEASE)
        if(NOT _cae_qt_core)
            get_target_property(_cae_qt_core Qt${QT_VERSION_MAJOR}::Core IMPORTED_LOCATION)
        endif()
        get_filename_component(_cae_qt_library_dir "${_cae_qt_core}" DIRECTORY)
        set(CAE_QT_PLUGIN_ROOT "" CACHE PATH "Optional Qt runtime plugin directory")
        if(NOT CAE_QT_PLUGIN_ROOT)
            set(CAE_QT_PLUGIN_ROOT
                "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
        endif()
        if(NOT EXISTS "${CAE_QT_PLUGIN_ROOT}/platforms/libqxcb.so")
            message(FATAL_ERROR "Qt XCB platform plugin not found under ${CAE_QT_PLUGIN_ROOT}")
        endif()
        if(NOT EXISTS "${CAE_QT_PLUGIN_ROOT}/xcbglintegrations/libqxcb-glx-integration.so")
            message(FATAL_ERROR "Qt GLX integration plugin not found under ${CAE_QT_PLUGIN_ROOT}")
        endif()

        # Do not recurse through a distro's /usr/lib directory. Qt's dynamically
        # loaded plugins also need modules such as QtSvg and QtXcbQpa.
        file(GLOB _cae_qt_libraries LIST_DIRECTORIES false
            "${_cae_qt_library_dir}/libQt${QT_VERSION_MAJOR}*.so*")
        install(FILES ${_cae_qt_libraries} DESTINATION ".")
        set(CAE_QT_LINUX_PLUGIN_DIRS
            "platforms;xcbglintegrations;imageformats;iconengines;platforminputcontexts;printsupport;tls;networkinformation"
            CACHE STRING "Qt plugin categories deployed with the Linux application")
        foreach(_category IN LISTS CAE_QT_LINUX_PLUGIN_DIRS)
            if(_category STREQUAL "platforms")
                # The supplied VTK/GLEW SDK uses GLX. Do not select an EGL-only
                # Wayland backend merely because it exists on the build host.
                set(_qt_plugins "${CAE_QT_PLUGIN_ROOT}/platforms/libqxcb.so")
            elseif(_category STREQUAL "xcbglintegrations")
                set(_qt_plugins "${CAE_QT_PLUGIN_ROOT}/xcbglintegrations/libqxcb-glx-integration.so")
            else()
                file(GLOB _qt_plugins LIST_DIRECTORIES false
                    "${CAE_QT_PLUGIN_ROOT}/${_category}/*.so")
            endif()
            if(_qt_plugins)
                install(FILES ${_qt_plugins} DESTINATION "qt-plugins/${_category}")
            endif()
        endforeach()
        # These libraries are loaded by name, rather than ELF NEEDED entries.
        set(_cae_linux_dlopen_libraries "")
        foreach(_library ssl crypto Xcursor)
            unset(_cae_dlopen_library CACHE)
            find_library(_cae_dlopen_library NAMES ${_library}
                lib${_library}.so.3 lib${_library}.so.1)
            if(NOT _cae_dlopen_library)
                message(FATAL_ERROR "Required Linux runtime library not found: ${_library}")
            endif()
            list(APPEND _cae_linux_dlopen_libraries "${_cae_dlopen_library}")
        endforeach()
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/cae-qt.conf"
            "[Paths]\nPrefix=.\nLibraries=.\nPlugins=qt-plugins\nTranslations=translations\n")
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/cae-qt.conf"
            DESTINATION "." RENAME qt.conf)

        # Keep VS's single launch entry: deploy files without install(TARGETS).
        set(_cae_linux_executables "$<TARGET_FILE:CAE_BASE>")
        if(TARGET CAE_SMESHNetgenRunner)
            list(APPEND _cae_linux_executables "$<TARGET_FILE:CAE_SMESHNetgenRunner>")
        endif()
        set(_cae_linux_libraries "$<TARGET_FILE:core>")
        foreach(_target IN LISTS CAE_RUNTIME_PLUGIN_TARGETS)
            if(TARGET ${_target})
                list(APPEND _cae_linux_libraries "$<TARGET_FILE:${_target}>")
            endif()
        endforeach()
        set(_cae_linux_project_files ${_cae_linux_executables} ${_cae_linux_libraries})
        set(_cae_linux_deploy_code [=[
            set(_root "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")
            set(_project_files "@_cae_linux_project_files@")
            set(_project_executables "@_cae_linux_executables@")
            set(_executables "")
            foreach(_file IN LISTS _project_files)
                if(NOT EXISTS "${_file}")
                    message(FATAL_ERROR "Build CAE_BASE before installing: ${_file}")
                endif()
                file(RELATIVE_PATH _relative "@CMAKE_BINARY_DIR@" "${_file}")
                get_filename_component(_subdir "${_relative}" DIRECTORY)
                file(INSTALL "${_file}" DESTINATION "${_root}/${_subdir}"
                    TYPE EXECUTABLE)
                # CMake appends SDK paths to the development RPATH. Remove
                # those paths from the deployed ELF, retaining relative lookup.
                set(_deployed "${_root}/${_relative}")
                list(FIND _project_executables "${_file}" _executable_index)
                if(NOT _executable_index EQUAL -1)
                    list(APPEND _executables "${_deployed}")
                endif()
                execute_process(COMMAND "@CMAKE_READELF@" -d "${_deployed}"
                    OUTPUT_VARIABLE _dynamic RESULT_VARIABLE _readelf_result)
                if(NOT _readelf_result EQUAL 0)
                    message(FATAL_ERROR "Cannot inspect runtime RPATH: ${_deployed}")
                endif()
                if(_dynamic MATCHES "\\((RPATH|RUNPATH)\\)[^\n]*\\[([^]]*)\\]")
                    set(_old_rpath "${CMAKE_MATCH_2}")
                    file(RPATH_CHANGE FILE "${_deployed}"
                        OLD_RPATH "${_old_rpath}" NEW_RPATH "$ORIGIN:$ORIGIN/..")
                endif()
            endforeach()
        ]=])
        # Include SDK, application and dlopen-loaded Qt plugins when collecting
        # the full runtime closure. The customer's OS supplies libc and drivers.
        string(APPEND _cae_linux_deploy_code [=[
            set(_dlopen_libraries "@_cae_linux_dlopen_libraries@")
            file(GLOB _libraries LIST_DIRECTORIES false
                "${_root}/*.so*" "${_root}/plugins/*.so")
            file(GLOB_RECURSE _qt_plugins LIST_DIRECTORIES false
                "${_root}/qt-plugins/*.so")
            foreach(_qt_plugin IN LISTS _qt_plugins)
                # These modules inherit CAE_BASE's transitive DT_RPATH. Drop
                # paths that assumed the Qt installation's original layout.
                file(RPATH_REMOVE FILE "${_qt_plugin}")
            endforeach()
            list(APPEND _libraries ${_qt_plugins} ${_dlopen_libraries})
            set(_real_libraries "")
            foreach(_library IN LISTS _libraries)
                get_filename_component(_library "${_library}" REALPATH)
                list(APPEND _real_libraries "${_library}")
            endforeach()
            list(REMOVE_DUPLICATES _real_libraries)
            set(_native_os_libraries
                    "^ld-linux.*" "^linux-vdso.*"
                    "^lib(c|m|mvec|pthread|dl|rt|util|resolv|anl)[.]so"
                    "^libnss_.*[.]so"
                    "^lib(GL|GLX|GLdispatch|OpenGL|EGL|GLESv[12](_CM)?|vulkan|gbm|drm[^.]*)[.]so"
                    "^lib(GLX|EGL)_[^.]+[.]so")
            file(GET_RUNTIME_DEPENDENCIES
                EXECUTABLES ${_executables} LIBRARIES ${_real_libraries}
                RESOLVED_DEPENDENCIES_VAR _resolved
                CONFLICTING_DEPENDENCIES_PREFIX _conflicts
                DIRECTORIES "${_root}"
                PRE_EXCLUDE_REGEXES ${_native_os_libraries})
            # RPATH edits change bytes but preserve the ELF build ID. Accept
            # duplicate paths only for the same build, including repeat installs.
            foreach(_name IN LISTS _conflicts_FILENAMES)
                set(_hash "")
                set(_build_id "")
                foreach(_candidate IN LISTS _conflicts_${_name})
                    file(SHA256 "${_candidate}" _candidate_hash)
                    execute_process(COMMAND "@CMAKE_COMMAND@" -E env LC_ALL=C
                        "@CMAKE_READELF@" -n "${_candidate}" OUTPUT_VARIABLE _notes)
                    set(_candidate_id "")
                    if(_notes MATCHES "Build ID: ([0-9a-f]+)")
                        set(_candidate_id "${CMAKE_MATCH_1}")
                    endif()
                    if(_hash AND NOT _hash STREQUAL _candidate_hash)
                        if(NOT _build_id OR NOT _build_id STREQUAL _candidate_id)
                            message(FATAL_ERROR "Conflicting runtime library ${_name}: ${_conflicts_${_name}}")
                        endif()
                    endif()
                    set(_hash "${_candidate_hash}")
                    set(_build_id "${_candidate_id}")
                endforeach()
                list(GET _conflicts_${_name} 0 _candidate)
                list(APPEND _resolved "${_candidate}")
            endforeach()
            # Explicitly copy dlopen dependencies as well as their ELF closure.
            list(APPEND _resolved ${_dlopen_libraries})
            list(REMOVE_DUPLICATES _resolved)
            foreach(_dependency IN LISTS _resolved)
                get_filename_component(_directory "${_dependency}" DIRECTORY)
                if(NOT _directory STREQUAL _root)
                    file(INSTALL "${_dependency}" DESTINATION "${_root}"
                        TYPE SHARED_LIBRARY FOLLOW_SYMLINK_CHAIN)
                endif()
            endforeach()
            # SDKs and Qt may expect their original lib/ directory layout.
            # All bundled libraries are flat here, with no build-host paths.
            file(GLOB _runtime_libraries LIST_DIRECTORIES false "${_root}/*.so*")
            set(_patched "")
            foreach(_runtime IN LISTS _runtime_libraries)
                get_filename_component(_runtime "${_runtime}" REALPATH)
                list(FIND _patched "${_runtime}" _patched_index)
                if(NOT _patched_index EQUAL -1)
                    continue()
                endif()
                list(APPEND _patched "${_runtime}")
                execute_process(COMMAND "@CMAKE_READELF@" -d "${_runtime}"
                    OUTPUT_VARIABLE _dynamic RESULT_VARIABLE _readelf_result)
                if(NOT _readelf_result EQUAL 0)
                    message(FATAL_ERROR "Cannot inspect runtime library: ${_runtime}")
                endif()
                if(_dynamic MATCHES "\\((RPATH|RUNPATH)\\)[^\n]*\\[([^]]*)\\]")
                    set(_old_rpath "${CMAKE_MATCH_2}")
                    if(NOT _old_rpath STREQUAL "$ORIGIN")
                        string(LENGTH "${_old_rpath}" _rpath_length)
                        string(LENGTH "$ORIGIN" _required_length)
                        if(_rpath_length LESS _required_length)
                            file(RPATH_REMOVE FILE "${_runtime}")
                        else()
                            file(RPATH_CHANGE FILE "${_runtime}"
                                OLD_RPATH "${_old_rpath}" NEW_RPATH "$ORIGIN")
                        endif()
                    endif()
                endif()
            endforeach()
            # Carry runtime data and the optional solver distribution when
            # installing into a separate delivery directory.
            if(NOT _root STREQUAL "@CMAKE_BINARY_DIR@")
                foreach(_asset thor-schemas tmsr_ext-resources tmsr_ext-cases Solvers)
                    if(IS_DIRECTORY "@CMAKE_BINARY_DIR@/${_asset}")
                        file(INSTALL "@CMAKE_BINARY_DIR@/${_asset}"
                            DESTINATION "${_root}" TYPE DIRECTORY USE_SOURCE_PERMISSIONS)
                    endif()
                endforeach()
            endif()
            # Open MPI loads device modules dynamically. Keep their external
            # Ubuntu ABIs inside the solver's own library search directory.
            set(_solver "${_root}/Solvers/ThorSwan")
            if(EXISTS "${_solver}/bin/thorMesh")
                # Open MPI checks for an SSH client even for local jobs.
                # Supply it on the solver's PATH without requiring apt on site.
                find_program(_solver_ssh NAMES ssh)
                if(NOT _solver_ssh)
                    message(FATAL_ERROR "Open MPI packaging requires an SSH client on the build machine")
                endif()
                file(INSTALL "${_solver_ssh}" DESTINATION "${_solver}/thirdparty/bin"
                    TYPE EXECUTABLE)
                file(GET_RUNTIME_DEPENDENCIES EXECUTABLES "${_solver_ssh}"
                    RESOLVED_DEPENDENCIES_VAR _ssh_dependencies
                    PRE_EXCLUDE_REGEXES ${_native_os_libraries})
                foreach(_dependency IN LISTS _ssh_dependencies)
                    file(INSTALL "${_dependency}" DESTINATION "${_solver}/thirdparty/lib"
                        TYPE SHARED_LIBRARY FOLLOW_SYMLINK_CHAIN)
                endforeach()
                if(EXISTS "/usr/share/doc/openssh-client/copyright")
                    file(INSTALL "/usr/share/doc/openssh-client/copyright"
                        DESTINATION "${_solver}/licenses/openssh-client" TYPE FILE)
                endif()
                set(_solver_library_dirs "@CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES@")
                foreach(_name libibverbs.so.1 libnl-3.so.200 libnl-route-3.so.200)
                    unset(_solver_dependency CACHE)
                    find_library(_solver_dependency NAMES "${_name}"
                        PATHS ${_solver_library_dirs})
                    if(NOT _solver_dependency)
                        message(FATAL_ERROR "Open MPI runtime library not found: ${_name}")
                    endif()
                    file(INSTALL "${_solver_dependency}"
                        DESTINATION "${_solver}/thirdparty/lib"
                        TYPE SHARED_LIBRARY FOLLOW_SYMLINK_CHAIN)
                endforeach()
            endif()
            message(STATUS "Linux desktop runtime deployed to ${_root}")
            # Retire the former customer-side installer from this output only.
            file(REMOVE "${_root}/install-ubuntu-runtime-deps.sh")
        ]=])
        string(CONFIGURE "${_cae_linux_deploy_code}" _cae_linux_deploy_code @ONLY)
        install(CODE "${_cae_linux_deploy_code}")
    endif()
endif()
