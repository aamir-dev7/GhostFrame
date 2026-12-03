# GhostFrame SDK: find_package(ghostframe) package. Installed at <GhostFrame>/sdk/lib/cmake/ghostframe/.
# Provides the imported target ghostframe::ghostframe (ghostframe_core.dll with its import library and headers) and
# ghostframe_PACKAGE_DIR, the GhostFrame folder a client executable has to run from.
include_guard(GLOBAL)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(ghostframe_FOUND FALSE)
    set(ghostframe_NOT_FOUND_MESSAGE "ghostframe is x64 only")
    return()
endif()

get_filename_component(_ghostframe_sdk_dir "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
get_filename_component(ghostframe_PACKAGE_DIR "${_ghostframe_sdk_dir}/.." ABSOLUTE)

if(MSVC)
    set(_ghostframe_import_lib "${_ghostframe_sdk_dir}/lib/ghostframe_core.lib")
else()
    set(_ghostframe_import_lib "${_ghostframe_sdk_dir}/lib/libghostframe_core.dll.a")
endif()

foreach(_ghostframe_required IN ITEMS "${_ghostframe_import_lib}" "${_ghostframe_sdk_dir}/include/ghostframe/ghostframe.h"
                                   "${ghostframe_PACKAGE_DIR}/ghostframe_core.dll")
    if(NOT EXISTS "${_ghostframe_required}")
        set(ghostframe_FOUND FALSE)
        set(ghostframe_NOT_FOUND_MESSAGE "ghostframe package is incomplete: ${_ghostframe_required} is missing")
        return()
    endif()
endforeach()

if(NOT TARGET ghostframe::ghostframe)
    add_library(ghostframe::ghostframe SHARED IMPORTED)
    set_target_properties(ghostframe::ghostframe PROPERTIES
        IMPORTED_LOCATION "${ghostframe_PACKAGE_DIR}/ghostframe_core.dll"
        IMPORTED_IMPLIB "${_ghostframe_import_lib}"
        INTERFACE_INCLUDE_DIRECTORIES "${_ghostframe_sdk_dir}/include")
endif()

unset(_ghostframe_required)
unset(_ghostframe_import_lib)
unset(_ghostframe_sdk_dir)
