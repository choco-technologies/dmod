dmod_add_tool(mkdmrpkg
    main.c
)

target_link_libraries(mkdmrpkg
    dmod_resource
)

target_include_directories(mkdmrpkg PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../lib/dmod_resource
)
