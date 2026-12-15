#================================================================================================================================
#   The profile of the 32-bit RISC-V with the extensions I (base), M (multiply), A (atomics), F (single precision float) and
#   C (compressed), the hardware float ABI ilp32f
#
#   The profile is of the instruction set and of the ABI, not of a chip: a module built for it runs on every core that has them
#   (the ESP32-P4 is one). What is the chip's - the drivers - is chosen by DMOD_CPU_FAMILY, as on the other architectures.
#
#   Zicsr and Zifencei are the instructions that the ISA split out of the base (CSR access, fence.i): every such core has them.
#   No other extension is used: the custom ones of a vendor (e.g. the PIE and the hardware loops of the ESP32-P4) are a choice of
#   the platform, and Zcmp has a silicon bug on the ESP32-P4 (an interrupt is taken with MIE clear when cm.push runs).
#
#   GCC makes position independent code for the RISC-V (-fPIC, -fPIE): the data of the module is reached relative to the PC and the
#   addresses through the GOT, which the loader relocates. The static libraries of the toolchain are not position independent, though
#   (libgcc: e.g. __udivdi3 takes the address of __clz_tab with lui/addi), and the pointers in the data are absolute words: the modules
#   are relocated by the table of the relocations in the section .got, as on the Xtensa (DMOD_USE_RELDYN, docs/reldyn.md: the words
#   and the instructions with an absolute address, the magic DMOD_RELDYN_MAGIC_RISCV). The relaxation
#   of the linker is off (-mno-relax, --no-relax): a module is linked at the address 0, and the linker would turn a PC-relative access
#   to the first 2 kB of it into an absolute one (lw a5,264(zero)), which is wrong once the module is loaded anywhere else.
#   Without the relaxation nothing is addressed relative to gp, so there is no small data either (-msmall-data-limit=0): .sdata and
#   .sbss would only be sections the linker scripts of the firmware and of the modules do not know.
#================================================================================================================================
set(DMOD_USE_STDLIB 	        OFF )
set(DMOD_USE_STDIO  	        OFF )
set(DMOD_USE_ASSERT 	        OFF )
set(DMOD_USE_PTHREAD            OFF )
set(DMOD_USE_MMAN   	        OFF )
set(DMOD_USE_DIRENT             OFF )
set(DMOD_USE_TIME   	        OFF )
set(DMOD_USE_TERMIOS            OFF )
set(DMOD_BUILD_TESTS            OFF )
set(DMOD_BUILD_TOOLS            OFF )
if (DMOD_MODE STREQUAL "DMOD_SYSTEM")
    set(DMOD_BUILD_EXAMPLES     OFF )
endif()

# The toolchain: a bare-metal riscv32 GCC that has the multilib rv32imafc_zicsr_zifencei/ilp32f (Espressif's by default; another
# one is chosen with -DRISCV32_TOOLCHAIN_PREFIX=riscv32-unknown-elf-)
set(RISCV32_TOOLCHAIN_PREFIX "riscv32-esp-elf-" CACHE STRING "Prefix of the riscv32 toolchain")

# Where it is looked for: the PATH first; then, for Espressif's, where ESP-IDF installs it (its install.sh puts riscv32-esp-elf into
# $IDF_TOOLS_PATH/tools/riscv32-esp-elf/<version>/riscv32-esp-elf/bin, also for the chips with a RISC-V ULP like the ESP32-S3, and only its
# export.sh puts it into the PATH - which a non-interactive shell, e.g. a step of a CI job, does not run). The newest version is taken.
find_program(RISCV32_GCC ${RISCV32_TOOLCHAIN_PREFIX}gcc)
if(NOT RISCV32_GCC AND RISCV32_TOOLCHAIN_PREFIX STREQUAL "riscv32-esp-elf-")
    set(_riscv32_esp_tool_dirs "")
    foreach(_idf_tools_root "$ENV{IDF_TOOLS_PATH}" "/tools/.espressif" "$ENV{HOME}/.espressif")
        if(NOT "${_idf_tools_root}" STREQUAL "" AND IS_DIRECTORY "${_idf_tools_root}/tools/riscv32-esp-elf")
            file(GLOB _dirs LIST_DIRECTORIES true "${_idf_tools_root}/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin")
            list(SORT _dirs ORDER DESCENDING)
            list(APPEND _riscv32_esp_tool_dirs ${_dirs})
        endif()
    endforeach()
    find_program(RISCV32_GCC ${RISCV32_TOOLCHAIN_PREFIX}gcc HINTS ${_riscv32_esp_tool_dirs} NO_DEFAULT_PATH)
endif()
if(NOT RISCV32_GCC)
    message(FATAL_ERROR "RISC-V GCC compiler not found (${RISCV32_TOOLCHAIN_PREFIX}gcc: not in the PATH, nor installed by ESP-IDF in "
        "IDF_TOOLS_PATH='$ENV{IDF_TOOLS_PATH}', /tools/.espressif, ~/.espressif)")
endif()
# (the other tools of the toolchain are next to its compiler)
get_filename_component(RISCV32_TOOLCHAIN_BIN_DIR "${RISCV32_GCC}" DIRECTORY)

find_program(RISCV32_GXX ${RISCV32_TOOLCHAIN_PREFIX}g++ HINTS ${RISCV32_TOOLCHAIN_BIN_DIR})
if(NOT RISCV32_GXX)
    message(FATAL_ERROR "RISC-V G++ compiler not found (${RISCV32_TOOLCHAIN_PREFIX}g++)")
endif()

find_program(RISCV32_LD ${RISCV32_TOOLCHAIN_PREFIX}ld HINTS ${RISCV32_TOOLCHAIN_BIN_DIR})
if(NOT RISCV32_LD)
    message(FATAL_ERROR "RISC-V linker not found (${RISCV32_TOOLCHAIN_PREFIX}ld)")
endif()

find_program(RISCV32_OBJDUMP ${RISCV32_TOOLCHAIN_PREFIX}objdump HINTS ${RISCV32_TOOLCHAIN_BIN_DIR})
if(NOT RISCV32_OBJDUMP)
    message(FATAL_ERROR "RISC-V objdump not found (${RISCV32_TOOLCHAIN_PREFIX}objdump)")
endif()

find_program(RISCV32_OBJCOPY ${RISCV32_TOOLCHAIN_PREFIX}objcopy HINTS ${RISCV32_TOOLCHAIN_BIN_DIR})
if(NOT RISCV32_OBJCOPY)
    message(FATAL_ERROR "RISC-V objcopy not found (${RISCV32_TOOLCHAIN_PREFIX}objcopy)")
endif()

find_program(RISCV32_AR ${RISCV32_TOOLCHAIN_PREFIX}ar HINTS ${RISCV32_TOOLCHAIN_BIN_DIR})
if(NOT RISCV32_AR)
    message(FATAL_ERROR "RISC-V ar not found (${RISCV32_TOOLCHAIN_PREFIX}ar)")
endif()

find_program(RISCV32_SIZE ${RISCV32_TOOLCHAIN_PREFIX}size HINTS ${RISCV32_TOOLCHAIN_BIN_DIR})
if(NOT RISCV32_SIZE)
    message(FATAL_ERROR "RISC-V size not found (${RISCV32_TOOLCHAIN_PREFIX}size)")
endif()

# (optional: only the debugging needs it)
find_program(RISCV32_GDB ${RISCV32_TOOLCHAIN_PREFIX}gdb HINTS ${RISCV32_TOOLCHAIN_BIN_DIR})

# ==============================================================================
#                         CMake Configuration
# ==============================================================================
set(DMOD_ARCH "riscv32-imafc-ilp32f" CACHE STRING "Target architecture")
set(DMOD_CPU "rv32imafc" CACHE STRING "Target CPU")
set(RISCV32_ISA_FLAGS "-march=rv32imafc_zicsr_zifencei -mabi=ilp32f -mno-relax -msmall-data-limit=0" CACHE STRING "Instruction set and ABI")
# the modules are relocated by the table of the relocations in the section .got (see the top and docs/reldyn.md)
set(DMOD_USE_RELDYN ON CACHE BOOL "Relocate the modules by the table of the words with addresses, in place of the GOT")
set(COMMON_DEFINE_FLAGS "-DDMOD_ARCH=\\\"${DMOD_ARCH}\\\" -DDMOD_CPU=\\\"${DMOD_CPU}\\\" -DDMOD_USE_RELDYN=1")
set(CPUCONFIG_CFLAGS "${RISCV32_ISA_FLAGS} -fstrict-volatile-bitfields ${COMMON_DEFINE_FLAGS}" CACHE STRING "C compiler flags")
set(CPUCONFIG_CXXFLAGS "${RISCV32_ISA_FLAGS} -fstrict-volatile-bitfields ${COMMON_DEFINE_FLAGS}" CACHE STRING "C++ compiler flags")
set(CPUCONFIG_ASMFLAGS "${RISCV32_ISA_FLAGS} ${COMMON_DEFINE_FLAGS}" CACHE STRING "ASM compiler flags")
set(CPUCONFIG_LDFLAGS "${RISCV32_ISA_FLAGS} -Wl,--no-relax -Wl,--gc-sections -Wl,-static" CACHE STRING "Linker flags")
set(CMAKE_C_COMPILER "${RISCV32_GCC}" CACHE STRING "C compiler")
set(CMAKE_CXX_COMPILER "${RISCV32_GXX}" CACHE STRING "C++ compiler")
set(CMAKE_LINKER "${RISCV32_LD}" CACHE STRING "Linker")
set(CMAKE_OBJDUMP "${RISCV32_OBJDUMP}" CACHE STRING "Objdump")
set(CMAKE_OBJCOPY "${RISCV32_OBJCOPY}" CACHE STRING "Objcopy")
set(CMAKE_SIZE "${RISCV32_SIZE}" CACHE STRING "Size")
set(CMAKE_AR "${RISCV32_AR}" CACHE STRING "Archiver")
if(RISCV32_GDB)
    set(CMAKE_GDB "${RISCV32_GDB}" CACHE STRING "GDB")
endif()
set(MAKE make CACHE STRING "Make")
set(MKDIR mkdir CACHE STRING "Mkdir")
set(RM rm CACHE STRING "Rm")
set(CMAKE_C_FLAGS "-Wall -std=c11 ${CPUCONFIG_CFLAGS}" CACHE STRING "C compiler flags")
set(CMAKE_CXX_FLAGS "-Wall -std=c++17 ${CPUCONFIG_CXXFLAGS}" CACHE STRING "C++ compiler flags")
set(CMAKE_ASM_FLAGS "${CPUCONFIG_ASMFLAGS}" CACHE STRING "ASM compiler flags")
set(CMAKE_ASM_FLAGS_DEBUG "${CPUCONFIG_ASMFLAGS} -g" CACHE STRING "ASM compiler flags for Debug")
set(CMAKE_EXE_LINKER_FLAGS "${CPUCONFIG_LDFLAGS}" CACHE STRING "Linker flags")

set(CMAKE_TRY_COMPILE_TARGET_TYPE "STATIC_LIBRARY" CACHE STRING "Try compile target type")
