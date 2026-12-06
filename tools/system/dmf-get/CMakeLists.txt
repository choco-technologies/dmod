# dmf-get builds twice from the same sources (see dmod_add_tool): as the host tool (DMOD_MODE=DMOD_SYSTEM) and as
# dmodOS modules (DMOD_MODE=DMOD_MODULE).
#
# On dmodOS the implementation (dmf_get.c: nearly everything) is the library module libdmfget, which stays in memory once,
# and the command dmf-get (main.c) is a thin module that only calls it - so a run of the command does not load and allocate
# the whole implementation again.
set(DMF_GET_LIB_DIR ${CMAKE_SOURCE_DIR}/tools/lib)

if(DMOD_MODULE)
    # ---- The library: the implementation ----
    # (the version of both modules is the one of dmod, as dmod_add_tool gives to a tool)
    if(NOT DEFINED DMOD_TOOL_VERSION)
        set(DMOD_TOOL_VERSION "${dmod_VERSION_MAJOR}.${dmod_VERSION_MINOR}")
    endif()
    set(DMOD_AUTHOR_NAME    "Patryk Kubiak")
    set(DMOD_STACK_SIZE     1024)
    set(DMOD_PRIORITY       0)
    set(DMOD_DMR_PATH       ${CMAKE_CURRENT_SOURCE_DIR}/libdmfget.dmr)
    set(DMOD_MAL_IMPLS)
    set(DMOD_DIF_IMPLS)

    # The parsers of the manifest, the dependencies and the resources are compiled into the library
    dmod_add_library(libdmfget ${DMOD_TOOL_VERSION}
        dmf_get.c
        dmf_fs.c
        ${DMF_GET_LIB_DIR}/dmod_manifest/dmod_manifest.c
        ${DMF_GET_LIB_DIR}/dmod_dependencies/dmod_dependencies.c
        ${DMF_GET_LIB_DIR}/dmod_resource/dmod_resource.c
        ${DMF_GET_LIB_DIR}/dmod_version/dmod_version.c
    )
    target_include_directories(libdmfget PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${DMF_GET_LIB_DIR}/dmod_manifest
        ${DMF_GET_LIB_DIR}/dmod_dependencies
        ${DMF_GET_LIB_DIR}/dmod_resource
        ${DMF_GET_LIB_DIR}/dmod_version
    )
    # libcurl is dmcurl (on top of dmhttp), the libc is dmlibc
    dmod_link_modules(libdmfget dmcurl dmlibc libzip)

    # ---- The command: only calls the library ----
    # (its stack is the one the library runs on: it is the stack of the command)
    set(DMOD_STACK_SIZE     16384)
    set(DMOD_DMR_PATH       ${CMAKE_CURRENT_SOURCE_DIR}/dmf-get.dmr)
    dmod_add_tool(dmf-get
        main.c
    )
    # The header of the API of the library is generated into the directory of the library's target
    target_include_directories(dmf-get PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
    add_dependencies(dmf-get libdmfget)
else()
    # Find curl
    find_package(CURL REQUIRED)

    dmod_add_tool(dmf-get
        main.c
        dmf_get.c
        dmf_fs.c
    )

    target_link_libraries(dmf-get
        dmod_manifest
        dmod_dependencies
        dmod_resource
        CURL::libcurl
    )

    target_include_directories(dmf-get PRIVATE
        ${DMF_GET_LIB_DIR}/dmod_manifest
        ${DMF_GET_LIB_DIR}/dmod_dependencies
        ${DMF_GET_LIB_DIR}/dmod_resource
    )
endif()
