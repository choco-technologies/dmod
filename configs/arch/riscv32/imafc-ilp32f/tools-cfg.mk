#================================================================================================================================
# 	Default tools configuration: RV32IMAFC, the ABI ilp32f (see tools-cfg.cmake)
#================================================================================================================================
DMOD_ARCH=riscv32-imafc-ilp32f
DMOD_CPU=rv32imafc

#
#	Toolchain configuration
#
ifeq ($(CROSS_COMPILE),)
	CROSS_COMPILE=riscv32-esp-elf-
endif
ifeq ($(CPUCONFIG_CFLAGS),)
	CPUCONFIG_CFLAGS=-march=rv32imafc_zicsr_zifencei -mabi=ilp32f -mno-relax -msmall-data-limit=0 -fstrict-volatile-bitfields -DDMOD_ARCH="$(DMOD_ARCH)" -DDMOD_CPU="$(DMOD_CPU)"
endif
ifeq ($(CPUCONFIG_CXXFLAGS),)
	CPUCONFIG_CXXFLAGS=-march=rv32imafc_zicsr_zifencei -mabi=ilp32f -mno-relax -msmall-data-limit=0 -fstrict-volatile-bitfields -DDMOD_ARCH="$(DMOD_ARCH)" -DDMOD_CPU="$(DMOD_CPU)"
endif
ifeq ($(CPUCONFIG_LDFLAGS),)
	CPUCONFIG_LDFLAGS=-march=rv32imafc_zicsr_zifencei -mabi=ilp32f -mno-relax -Wl,--no-relax
endif
CC=$(CROSS_COMPILE)gcc
CXX=$(CROSS_COMPILE)g++
LD=$(CROSS_COMPILE)ld
OBJDUMP=$(CROSS_COMPILE)objdump
OBJCOPY=$(CROSS_COMPILE)objcopy
AR=$(CROSS_COMPILE)ar
SIZE=$(CROSS_COMPILE)size
MAKE=make
MKDIR=mkdir
RM=rm
CFLAGS=-Wall -std=c11 $(CPUCONFIG_CFLAGS)
CXXFLAGS=-Wall -std=c++17 $(CPUCONFIG_CXXFLAGS)
LFLAGS=$(CPUCONFIG_LDFLAGS)
