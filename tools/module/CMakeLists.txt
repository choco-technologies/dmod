# The tools built as modules in DMOD_MODE=DMOD_MODULE. A tool is listed here when its sources do not need what only the
# host has; the directory of the tool is the same one that builds it for the host (tools/system/<tool>).
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../system/dmf-get ${CMAKE_CURRENT_BINARY_DIR}/dmf-get)
