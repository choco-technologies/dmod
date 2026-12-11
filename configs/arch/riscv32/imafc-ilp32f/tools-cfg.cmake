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
#   addresses through the GOT, which the loader relocates - the same as on the ARM, no table of relocations is needed. The relaxation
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

find_program(RISCV32_GCC ${RISCV32_TOOLCHAIN_PREFIX}gcc)
if(NOT RISCV32_GCC)
    message(FATAL_ERROR "RISC-V GCC compiler not found (${RISCV32_TOOLCHAIN_PREFIX}gcc)")
endif()

find_program(RISCV32_GXX ${RISCV32_TOOLCHAIN_PREFIX}g++)
if(NOT RISCV32_GXX)
    message(FATAL_ERROR "RISC-V G++ compiler not found (${RISCV32_TOOLCHAIN_PREFIX}g++)")
endif()

find_program(RISCV32_LD ${RISCV32_TOOLCHAIN_PREFIX}ld)
if(NOT RISCV32_LD)
    message(FATAL_ERROR "RISC-V linker not found (${RISCV32_TOOLCHAIN_PREFIX}ld)")
endif()

find_program(RISCV32_OBJDUMP ${RISCV32_TOOLCHAIN_PREFIX}objdump)
if(NOT RISCV32_OBJDUMP)
    message(FATAL_ERROR "RISC-V objdump not found (${RISCV32_TOOLCHAIN_PREFIX}objdump)")
endif()

find_program(RISCV32_OBJCOPY ${RISCV32_TOOLCHAIN_PREFIX}objcopy)
if(NOT RISCV32_OBJCOPY)
    message(FATAL_ERROR "RISC-V objcopy not found (${RISCV32_TOOLCHAIN_PREFIX}objcopy)")
endif()

find_program(RISCV32_AR ${RISCV32_TOOLCHAIN_PREFIX}ar)
if(NOT RISCV32_AR)
    message(FATAL_ERROR "RISC-V ar not found (${RISCV32_TOOLCHAIN_PREFIX}ar)")
endif()

find_program(RISCV32_SIZE ${RISCV32_TOOLCHAIN_PREFIX}size)
if(NOT RISCV32_SIZE)
    message(FATAL_ERROR "RISC-V size not found (${RISCV32_TOOLCHAIN_PREFIX}size)")
endif()

# (optional: only the debugging needs it)
find_program(RISCV32_GDB ${RISCV32_TOOLCHAIN_PREFIX}gdb)

# ==============================================================================
#                         CMake Configuration
# ==============================================================================
set(DMOD_ARCH "riscv32-imafc-ilp32f" CACHE STRING "Target architecture")
set(DMOD_CPU "rv32imafc" CACHE STRING "Target CPU")
set(RISCV32_ISA_FLAGS "-march=rv32imafc_zicsr_zifencei -mabi=ilp32f -mno-relax -msmall-data-limit=0" CACHE STRING "Instruction set and ABI")
set(COMMON_DEFINE_FLAGS "-DDMOD_ARCH=\\\"${DMOD_ARCH}\\\" -DDMOD_CPU=\\\"${DMOD_CPU}\\\"")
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
