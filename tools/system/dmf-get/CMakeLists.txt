# dmf-get builds twice from the same sources (see dmod_add_tool): as the host tool (DMOD_MODE=DMOD_SYSTEM) and as
# an application module of dmodOS (DMOD_MODE=DMOD_MODULE).
set(DMF_GET_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../lib)

if(DMOD_MODULE)
    set(DMOD_AUTHOR_NAME    "Patryk Kubiak")
    set(DMOD_STACK_SIZE     8192)
    set(DMOD_PRIORITY       0)
    set(DMOD_DMR_PATH       ${CMAKE_CURRENT_SOURCE_DIR}/dmf-get.dmr)
    set(DMOD_MAL_IMPLS)
    set(DMOD_DIF_IMPLS)

    # The parsers of the manifest, the dependencies and the resources are compiled into the module
    dmod_add_tool(dmf-get
        main.c
        dmf_fs.c
        ${DMF_GET_LIB_DIR}/dmod_manifest/dmod_manifest.c
        ${DMF_GET_LIB_DIR}/dmod_dependencies/dmod_dependencies.c
        ${DMF_GET_LIB_DIR}/dmod_resource/dmod_resource.c
        ${DMF_GET_LIB_DIR}/dmod_version/dmod_version.c
    )
    target_include_directories(dmf-get PRIVATE
        ${DMF_GET_LIB_DIR}/dmod_manifest
        ${DMF_GET_LIB_DIR}/dmod_dependencies
        ${DMF_GET_LIB_DIR}/dmod_resource
        ${DMF_GET_LIB_DIR}/dmod_version
    )
    # libcurl is dmcurl (on top of dmhttp), the libc is dmlibc
    dmod_link_modules(dmf-get dmcurl dmlibc)
else()
    # Find curl
    find_package(CURL REQUIRED)

    dmod_add_tool(dmf-get
        main.c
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
