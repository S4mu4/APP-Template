cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(app-template)

# Build this project as a position-independent shared object (.so) that the base
# firmware loads at runtime via dlopen()/esp_elf_open(). The whole image maps as
# one contiguous segment, so external firmware symbols (FreeRTOS, libc, drivers,
# the manifest API, …) resolve at load time from the base firmware's exported
# symbol table (base-firmware: main/elf_customer_symbols.c).
set(ELF_COMPONENTS "")

# Extra .c sources to compile INTO the .so as position-independent code.
# Use this when you need a library whose prebuilt .a is non-PIC (linking the .a
# into a -shared object gives "dangerous relocation"): pass its *.c sources here
# instead so project_so compiles them with -fPIC. Empty for a plain app.
#   set(ELF_LIBS
#       "${CMAKE_SOURCE_DIR}/managed_components/<comp>/src/foo.c")
set(ELF_LIBS "")

include(elf_loader)

# project_so() reads COMPILE_INCLUDE_DIRECTORIES, which IDF never populates.
# Collect INTERFACE_INCLUDE_DIRECTORIES from every idf:: target so app sources
# can #include any in-tree header.
idf_build_get_property(_build_comps BUILD_COMPONENTS)
idf_build_get_property(_build_dir   BUILD_DIR)
set(_inc_dirs "")
foreach(_comp ${_build_comps})
    if(TARGET idf::${_comp})
        get_target_property(_dirs idf::${_comp} INTERFACE_INCLUDE_DIRECTORIES)
        if(_dirs)
            list(APPEND _inc_dirs ${_dirs})
        endif()
    endif()
endforeach()
list(APPEND _inc_dirs "${_build_dir}/config")   # sdkconfig.h
list(REMOVE_DUPLICATES _inc_dirs)
idf_build_set_property(COMPILE_INCLUDE_DIRECTORIES "${_inc_dirs}")

# Produces build/app-template.so
project_so(app-template)

# ── Deploy the built bundle to the app store after every build ────────────────
# Produces <APPSTORE_ROOT>/<APPSTORE_ID>/{<APPSTORE_ID>.so, manifest.json, ui.html}
# matching the layout the device's install API fetches. Point APPSTORE_ROOT at
# your store location, or delete this block and copy the three files manually.
set(APPSTORE_ID   "hello-world")     # manifest id (NOT the cmake project name)
set(APPSTORE_ROOT "S:/apps")         # app store root served by the store server
add_custom_command(TARGET so POST_BUILD
    COMMAND powershell -NoProfile -ExecutionPolicy Bypass
        -File ${CMAKE_SOURCE_DIR}/../tools/deploy_appstore.ps1
        -AppId ${APPSTORE_ID}
        -Binary ${CMAKE_BINARY_DIR}/${CMAKE_PROJECT_NAME}.so
        -AssetsDir ${CMAKE_SOURCE_DIR}/appstore
        -DestRoot ${APPSTORE_ROOT}
    COMMENT "[appstore] Deploying ${APPSTORE_ID} -> ${APPSTORE_ROOT}/${APPSTORE_ID}"
    VERBATIM
)
