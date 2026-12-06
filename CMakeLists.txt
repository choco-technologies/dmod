cmake_minimum_required(VERSION 3.18)

# ===========================================================================
# 						Paths and directories
# ===========================================================================

if (NOT DEFINED DMOD_DIR)
	set(DMOD_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if (NOT DEFINED DMOD_BUILD_DIR)
	set(DMOD_BUILD_DIR "${CMAKE_CURRENT_BINARY_DIR}")
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_definitions(-DNDEBUG)
endif()

set(DMOD_PATHS "${DMOD_DIR}/paths.cmake")

# ===========================================================================
# 						Include the configurations
# ===========================================================================
include(${DMOD_PATHS})
message(STATUS "Using DMOD_TOOLS: ${DMOD_TOOLS}")
if (DEFINED DMOD_TOOLS)
	include(${DMOD_TOOLS})
else()
	message(WARNING "DMOD_TOOLS not defined, using default values")
endif()

# ===========================================================================
# 						Project definition
# ===========================================================================
# Set some basic project attributes
project (dmod
	VERSION ${DMOD_VERSION_NUMERIC}
	DESCRIPTION "Library for managing of dynamic modules")
# project() clears the patch component for two-part versions such as 1.0.
if("${dmod_VERSION_PATCH}" STREQUAL "")
    set(dmod_VERSION_PATCH 0)
endif()

option(DMOD_BUILD_DEB "Enable Debian packaging of the host tools and loader" OFF)
if(DMOD_BUILD_DEB)
	if(NOT CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
		message(FATAL_ERROR "DMOD_BUILD_DEB requires a standalone DMOD build")
	endif()
	if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_CROSSCOMPILING)
		message(FATAL_ERROR "DMOD_BUILD_DEB requires a native Linux build")
	endif()
	if(NOT DMOD_MODE STREQUAL "DMOD_SYSTEM" OR NOT DMOD_BUILD_TOOLS)
		message(FATAL_ERROR "DMOD_BUILD_DEB requires DMOD_MODE=DMOD_SYSTEM and DMOD_BUILD_TOOLS=ON")
	endif()
	find_program(DMOD_DPKG_DEB dpkg-deb REQUIRED)
	find_program(DMOD_DPKG_SHLIBDEPS dpkg-shlibdeps REQUIRED)
	# Keep installed tools independent of the build tree. Match dmf-get's
	# working-directory defaults, while preserving explicitly customized paths.
	if(DMOD_REPO_DIR STREQUAL DMOD_DMF_DIR)
		set(DMOD_REPO_DIR "./dmf")
	endif()
	if(DMOD_REPO_PATHS STREQUAL "${DMOD_DMF_DIR}${DMOD_ARRAY_SEP}${DMOD_DMFC_DIR}")
		set(DMOD_REPO_PATHS "./dmf${DMOD_ARRAY_SEP}./dmfc")
	endif()
endif()

# ===========================================================================
# 						Configuration file
# ===========================================================================
if(DMOD_MODE STREQUAL "DMOD_SYSTEM")
	set(DMOD_SYSTEM ON)
	set(DMOD_MODULE OFF)
	add_definitions(-DDMOD_SYSTEM)	
elseif(DMOD_MODE STREQUAL "DMOD_MODULE")
	set(DMOD_SYSTEM OFF)
	set(DMOD_MODULE ON)
	set(DMOD_BUILD_TESTS OFF)
	add_definitions(-DDMOD_MODULE -DDMOD_BUILD_DIR="${DMOD_BUILD_DIR}")
else()
	message(FATAL_ERROR "Unknown DMOD_MODE: ${DMOD_MODE}")
endif()

# The profile of the architecture (DMOD_TOOLS) switches DMOD_USE_RELDYN on when the modules are relocated by the table in the
# section .got (docs/reldyn.md). Its flags reach the modules; this is for what is built here, the loader.
if(DMOD_USE_RELDYN)
	add_definitions(-DDMOD_USE_RELDYN=1)
	# DMOD_CODE_ALIAS "low:high:offset;...": the memory that is executed at another address than it is written at
	set(DMOD_CODE_ALIAS_INITIALIZER "")
	foreach(DMOD_CODE_ALIAS_RANGE IN LISTS DMOD_CODE_ALIAS)
		string(REPLACE ":" ";" DMOD_CODE_ALIAS_PARTS "${DMOD_CODE_ALIAS_RANGE}")
		list(LENGTH DMOD_CODE_ALIAS_PARTS DMOD_CODE_ALIAS_LENGTH)
		if(NOT DMOD_CODE_ALIAS_LENGTH EQUAL 3)
			message(FATAL_ERROR "DMOD_CODE_ALIAS: '${DMOD_CODE_ALIAS_RANGE}' is not low:high:offset")
		endif()
		list(GET DMOD_CODE_ALIAS_PARTS 0 DMOD_CODE_ALIAS_LOW)
		list(GET DMOD_CODE_ALIAS_PARTS 1 DMOD_CODE_ALIAS_HIGH)
		list(GET DMOD_CODE_ALIAS_PARTS 2 DMOD_CODE_ALIAS_OFFSET)
		string(APPEND DMOD_CODE_ALIAS_INITIALIZER "{ ${DMOD_CODE_ALIAS_LOW}UL, ${DMOD_CODE_ALIAS_HIGH}UL, ${DMOD_CODE_ALIAS_OFFSET}UL }, ")
	endforeach()
	if(DMOD_CODE_ALIAS_INITIALIZER)
		add_compile_definitions("DMOD_CODE_ALIAS_MAP=${DMOD_CODE_ALIAS_INITIALIZER}")
	endif()
endif()

add_definitions(-DON=1 -DOFF=0)

# ===========================================================================
# 						Mock Memory Configuration
# ===========================================================================
if (DEFINED DMOD_MEMORY)
	# Split by semicolon to support multiple memory regions
	string(REPLACE ";" "|" DMOD_MEMORY_LIST "${DMOD_MEMORY}")
	string(REPLACE "|" ";" DMOD_MEMORY_LIST "${DMOD_MEMORY_LIST}")
	
	set(DMOD_MEMORY_COUNT 0)
	foreach(MEMORY_REGION ${DMOD_MEMORY_LIST})
		string(REGEX MATCH "^([0-9a-fA-F]+):(.+)$" DMOD_MEMORY_MATCH "${MEMORY_REGION}")
		if (DMOD_MEMORY_MATCH)
			set(ADDR ${CMAKE_MATCH_1})
			set(FILE ${CMAKE_MATCH_2})
			message(STATUS "Mock memory region ${DMOD_MEMORY_COUNT}: address=0x${ADDR}, file=${FILE}")
			
			add_definitions(-DDMOD_MEMORY_MOCK_ADDRESS_${DMOD_MEMORY_COUNT}=0x${ADDR})
			add_definitions(-DDMOD_MEMORY_MOCK_FILE_${DMOD_MEMORY_COUNT}="${FILE}")
			
			math(EXPR DMOD_MEMORY_COUNT "${DMOD_MEMORY_COUNT} + 1")
			
			if (DMOD_MEMORY_COUNT GREATER 5)
				message(WARNING "Maximum 5 mock memory regions supported. Additional regions will be ignored.")
				break()
			endif()
		else()
			message(WARNING "Invalid memory region format: ${MEMORY_REGION}. Expected format: address:filepath")
		endif()
	endforeach()
	
	if (DMOD_MEMORY_COUNT GREATER 0)
		add_definitions(-DDMOD_MEMORY_MOCK_COUNT=${DMOD_MEMORY_COUNT})
		add_definitions(-DDMOD_MEMORY_MOCK_ENABLED=1)
	else()
		message(WARNING "No valid memory regions found in DMOD_MEMORY")
	endif()
endif()

# ===========================================================================
# 						Force-build the custom printf implementation for tests
# ===========================================================================
# DMOD_IMPLEMENT_PRINTF defaults OFF whenever DMOD_USE_STDIO is ON (the normal case
# for host/test builds - see dmod-defaults.cmake), which also means Dmod_Printf/
# Dmod_SnPrintf route straight to the real libc vsnprintf rather than dmod_prf.c's
# Dmod_VSnPrintf_Impl/Dmod_SnPrintf_Impl. Force it ON here so dmod_prf.c is compiled
# into dmod_system and its own tests (tests_dmod_snprintf, which calls the _Impl
# functions directly to bypass the libc-backed macro path) can actually exercise it.
if (DMOD_BUILD_TESTS)
	set(DMOD_IMPLEMENT_PRINTF ON CACHE BOOL "Build the custom printf implementation" FORCE)
endif()

# ===========================================================================
# 						Checks if code coverage is possible (if gcovr is installed)
# ===========================================================================
if (DMOD_BUILD_TESTS)
	find_program(GCOVR gcovr)

	# Check if GCOVR was found and if compiler id is GNU or Clang
	if (GCOVR AND (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
		message(STATUS "gcovr found: ${GCOVR}")
		set(DMOD_COVERAGE ON)

		set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} --coverage -O0 -g")
    	set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} --coverage -O0 -g")
    	set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} --coverage")
	else()
		message(WARNING "gcovr not found or compiler is not GNU/Clang, code coverage will not be available")
		set(DMOD_COVERAGE OFF)
	endif()
endif()

# ===========================================================================
# 						Unit Tests Coverage
# ===========================================================================
if (DMOD_COVERAGE)
	# Add the coverage target
	set(EXCLUDED_DIRS "tests" "examples" "scripts" "src/system/if" "lib" "templates")
	set(EXCLUDE_DIRS --exclude "${DMOD_BUILD_DIR}")

	foreach(dir ${EXCLUDED_DIRS})
		list(APPEND EXCLUDE_DIRS --exclude ${DMOD_DIR}/${dir})
	endforeach()

	add_custom_target(coverage ALL
		COMMAND ${GCOVR} 
			-r "${DMOD_DIR}"
			${EXCLUDE_DIRS}
			--sort-percentage

			--print-summary
			--html --html-details -o ${DMOD_COVERAGE_FILE_PATH}
		WORKING_DIRECTORY ${DMOD_BUILD_DIR}
		COMMENT "Generating code coverage report"
	)

	# Verification of minimum coverage
	add_custom_target(coverage_check
		COMMAND ${GCOVR} 
			-r "${DMOD_DIR}"
			${EXCLUDE_DIRS}

			--fail-under-line ${DMOD_MIN_COVERAGE}
		WORKING_DIRECTORY ${DMOD_BUILD_DIR}
		COMMENT "Checking code coverage (Should be at least ${DMOD_MIN_COVERAGE}%)"
	)

endif()

# ===========================================================================
# 						Subdirectories
# ===========================================================================
add_subdirectory(scripts)
add_subdirectory(inc)
add_subdirectory(lib)
add_subdirectory(src)
if (DMOD_BUILD_TESTS)
	add_subdirectory(tests)
endif()
if (DMOD_BUILD_EXAMPLES)
	add_subdirectory(examples)
elseif(DMOD_BUILD_DEB)
	# The loader is part of the host package even when examples are disabled.
	add_subdirectory(examples/system/dmod_loader)
endif()
# The profiles of the MCUs switch the tools of the host off. DMOD_BUILD_TOOL_MODULES builds the ones that are modules too
# (tools/module, see dmod_add_tool) for such a profile.
option(DMOD_BUILD_TOOL_MODULES "Build the tools that are modules too (DMOD_MODE=DMOD_MODULE)" OFF)
if (DMOD_BUILD_TOOLS OR (DMOD_MODULE AND DMOD_BUILD_TOOL_MODULES))
	add_subdirectory(tools)
endif()
if (DMOD_BUILD_TEMPLATES)
	add_subdirectory(templates)
endif()

# Create a simple configuration header
configure_file(dmod-config.h.in dmod-config.h)
# Prepare the info file for the makefiles
configure_file(scripts/dmod-info.mk.in ${DMOD_DIR}/dmod-info.mk)
# Prepare the version file
configure_file(${DMOD_VERSION_IN_FILE_PATH} ${DMOD_VERSION_FILE_PATH} @ONLY)

# ===========================================================================
#       				Main library
# ===========================================================================
add_library(dmod INTERFACE)

target_link_libraries(dmod INTERFACE dmod_inc dmod_common)
if (DMOD_USE_FASTLZ)
	target_link_libraries(dmod INTERFACE dmod_fastlz)
endif()
if (DMOD_USE_DMCOMP)
	target_link_libraries(dmod INTERFACE dmod_dmcomp)
endif()
if (DMOD_SYSTEM)
	target_link_libraries(dmod INTERFACE dmod_system)
elseif (DMOD_MODULE)
	target_link_libraries(dmod INTERFACE dmod_module)
endif()

# ===========================================================================
#       			DMP Package Creation
# ===========================================================================
# Check if we should create DMP packages (only in MODULE mode)
if(DMOD_MODULE AND DEFINED DMOD_PACKAGE_NAME AND NOT "${DMOD_PACKAGE_NAME}" STREQUAL "")
    # Find todmp tool
    find_program(TODMP 
            todmp
            HINTS ${DMOD_TOOLS_BIN_DIR}
            )
    
    if(TODMP)
        message(STATUS "todmp found: ${TODMP}")
        message(STATUS "Will create DMP packages for package name: ${DMOD_PACKAGE_NAME}")
        
        # Set main module name if provided
        set(MAIN_MODULE_ARG "")
        if(DEFINED DMOD_MAIN_MODULE_NAME AND NOT "${DMOD_MAIN_MODULE_NAME}" STREQUAL "")
            set(MAIN_MODULE_ARG ${DMOD_MAIN_MODULE_NAME})
            message(STATUS "  Main module will be: ${DMOD_MAIN_MODULE_NAME}")
        endif()
        
        # Create custom target for DMP package creation
        set(DMP_DMF_OUTPUT "${DMOD_BUILD_DIR}/dmp/${DMOD_PACKAGE_NAME}_dmf.dmp")
        set(DMP_DMFC_OUTPUT "${DMOD_BUILD_DIR}/dmp/${DMOD_PACKAGE_NAME}_dmfc.dmp")
        
        file(MAKE_DIRECTORY ${DMOD_BUILD_DIR}/dmp)
        
        add_custom_target(dmp_package ALL
            COMMAND ${TODMP} ${DMOD_PACKAGE_NAME} ${DMOD_DMF_DIR} ${DMP_DMF_OUTPUT} ${MAIN_MODULE_ARG}
            COMMENT "Creating DMP package from DMF modules: ${DMP_DMF_OUTPUT}"
            VERBATIM
        )
        
        # Create DMFC package if todmfc is available
        find_program(TODMFC 
                todmfc
                HINTS ${DMOD_TOOLS_BIN_DIR}
                )
        if(TODMFC)
            add_custom_target(dmp_package_dmfc ALL
                COMMAND ${TODMP} ${DMOD_PACKAGE_NAME} ${DMOD_DMFC_DIR} ${DMP_DMFC_OUTPUT} ${MAIN_MODULE_ARG}
                COMMENT "Creating DMP package from DMFC modules: ${DMP_DMFC_OUTPUT}"
                VERBATIM
            )
        endif()
    else()
        message(WARNING "todmp not found, DMP packages will not be created")
    endif()
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR AND DMOD_SYSTEM)
	include(scripts/install-sdk.cmake)
endif()

if(DMOD_BUILD_DEB)
	include(scripts/debian-package.cmake)
endif()
