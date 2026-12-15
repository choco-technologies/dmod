# Generates the table of the relocations of a module (DMOD_USE_RELDYN, see docs/reldyn.md)
#
# Run as a script: cmake -DELF=<linked module without the table> -DREADELF=<readelf of the toolchain> -DOUT=<C file> -P reldyn.cmake
#
# The ELF was linked with -Wl,-q, so it keeps the relocations of the places that hold an absolute address. The table has the offsets of
# the words that hold one (32 bits each, ascending) - what the loader adds the address of the load to - and, on the RISC-V, the
# instructions that hold a part of one (lui/addi/sw...: the static libraries of the toolchain are not position independent) with the
# address they were linked with. It leaves out the words in .header, .inputs and .outputs: the loader relocates them itself. A relocation
# of an absolute address that the loader cannot apply stops the build: the module would run with an address linked at zero.
cmake_minimum_required(VERSION 3.18)

foreach(var ELF READELF OUT)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "reldyn.cmake: ${var} is not defined")
    endif()
endforeach()

execute_process(
    COMMAND ${READELF} -r -W ${ELF}
    OUTPUT_VARIABLE RELOCATIONS
    RESULT_VARIABLE RESULT
)
if(NOT RESULT EQUAL 0)
    message(FATAL_ERROR "reldyn.cmake: ${READELF} failed on ${ELF}")
endif()

# The undefined weak symbols are 0 in the module (a NULL pointer, a function that is not there): an address of them is not relocated
execute_process(
    COMMAND ${READELF} -s -W ${ELF}
    OUTPUT_VARIABLE SYMBOLS
    RESULT_VARIABLE RESULT
)
if(NOT RESULT EQUAL 0)
    message(FATAL_ERROR "reldyn.cmake: ${READELF} -s failed on ${ELF}")
endif()
string(REPLACE "\n" ";" SYMBOL_LINES "${SYMBOLS}")
set(UNDEFINED_WEAK "")
foreach(LINE IN LISTS SYMBOL_LINES)
    if(LINE MATCHES "^ *[0-9]+: +[0-9a-f]+ +[0-9]+ +[A-Z_]+ +WEAK +[A-Z_]+ +UND +([^ ]+)$")
        list(APPEND UNDEFINED_WEAK "${CMAKE_MATCH_1}")
    endif()
endforeach()

string(REPLACE "\n" ";" LINES "${RELOCATIONS}")
set(SECTION "")
set(OFFSETS "")
set(INSN_KINDS HI20 LO12_I LO12_S)              # the order of the kinds in the table (DMOD_RELDYN_MAGIC_RISCV, dmod_ldr.c Reldyn_Insn_t)
foreach(KIND IN LISTS INSN_KINDS)
    set(INSN_${KIND} "")
endforeach()
foreach(LINE IN LISTS LINES)
    if(LINE MATCHES "^Relocation section '([^']+)'")
        set(SECTION "${CMAKE_MATCH_1}")
    elseif(LINE MATCHES "^([0-9a-f]+)[ ]+[0-9a-f]+[ ]+(R_[A-Z0-9_]+)")
        set(OFFSET "${CMAKE_MATCH_1}")
        set(TYPE "${CMAKE_MATCH_2}")
        # the words that the loader relocates itself, and the relocations of what is not loaded (debug, properties)
        if(SECTION MATCHES "^\\.rela\\.(header|inputs|outputs|got|xt\\.|debug|comment|note|riscv\\.attributes)")
            continue()
        endif()
        # the symbol and the addend: "<value> <name> + <addend>", or only the addend when there is no symbol
        set(SYMBOL "")
        set(ADDRESS "")
        if(LINE MATCHES "R_[A-Z0-9_]+[ ]+([0-9a-f]+)[ ]+([^ ]+) ([+-]) ([0-9a-f]+)$")
            set(SYMBOL "${CMAKE_MATCH_2}")
            math(EXPR ADDRESS "0x${CMAKE_MATCH_1} ${CMAKE_MATCH_3} 0x${CMAKE_MATCH_4}" OUTPUT_FORMAT HEXADECIMAL)
        elseif(LINE MATCHES "R_[A-Z0-9_]+[ ]+([0-9a-f]+)$")
            math(EXPR ADDRESS "0x${CMAKE_MATCH_1}" OUTPUT_FORMAT HEXADECIMAL)
        endif()
        if(NOT SYMBOL STREQUAL "" AND SYMBOL IN_LIST UNDEFINED_WEAK)
            continue()
        endif()
        # an address in a word (a literal, a pointer in the data)
        if(TYPE MATCHES "^R_(XTENSA_32|XTENSA_PLT|RISCV_32)$")
            list(APPEND OFFSETS "${OFFSET}")
        # a part of an address in an instruction (RISC-V): the loader needs the whole address it was linked with
        elseif(TYPE MATCHES "^R_RISCV_(HI20|LO12_I|LO12_S)$")
            set(KIND "${CMAKE_MATCH_1}")
            if(ADDRESS STREQUAL "")
                message(FATAL_ERROR "reldyn.cmake: no address in the relocation ${TYPE} at 0x${OFFSET} of ${ELF}: '${LINE}'")
            endif()
            math(EXPR ADDRESS "${ADDRESS}" OUTPUT_FORMAT HEXADECIMAL)
            list(APPEND INSN_${KIND} "${OFFSET}:${ADDRESS}")
        # the other absolute addresses the loader does not know: the module would run with them linked at zero
        elseif(TYPE MATCHES "^R_RISCV_(64|RVC_LUI|TPREL_|TLS_|COPY|JUMP_SLOT|IRELATIVE|RELATIVE)")
            message(FATAL_ERROR "reldyn.cmake: ${TYPE} at 0x${OFFSET} of ${ELF} (${SECTION}) is an absolute address that the loader "
                "cannot relocate")
        endif()
        # (the others are relative to the place, e.g. R_RISCV_PCREL_*, CALL, BRANCH, JAL, GOT_HI20, ADD/SUB: they need nothing)
    endif()
endforeach()

# 8 hex digits each: the order of the strings is the order of the numbers
list(REMOVE_DUPLICATES OFFSETS)
list(SORT OFFSETS)

set(BODY "")
set(COUNT 0)
foreach(OFFSET IN LISTS OFFSETS)
    string(APPEND BODY "    0x${OFFSET}u,\n")
    math(EXPR COUNT "${COUNT} + 1")
endforeach()

set(INSN_COUNTS "")
set(INSN_TOTAL 0)
foreach(KIND IN LISTS INSN_KINDS)
    list(REMOVE_DUPLICATES INSN_${KIND})
    list(SORT INSN_${KIND})
    list(LENGTH INSN_${KIND} PAIRS)
    string(APPEND INSN_COUNTS " ${PAIRS}u,")
    math(EXPR INSN_TOTAL "${INSN_TOTAL} + ${PAIRS}")
    foreach(PAIR IN LISTS INSN_${KIND})
        string(REPLACE ":" ";" PAIR "${PAIR}")
        list(GET PAIR 0 OFFSET)
        list(GET PAIR 1 ADDRESS)
        string(APPEND BODY "    0x${OFFSET}u, ${ADDRESS}u,     /* ${KIND} */\n")
    endforeach()
endforeach()

# The section .got can have the entries of the GOT that the linker made (the addresses of what the code takes through the GOT)
# before or after this table: it starts with the magic (odd: it must pass for an offset in the module on the host) and the counts, so
# that the loader finds it. The magic 1: the words only (the format of every module that has no instruction to relocate); 3: the RISC-V,
# with the counts of the instructions of each kind after the count of the words and their pairs after the words.
if(INSN_TOTAL EQUAL 0)
    math(EXPR TABLE_WORDS "${COUNT} + 2")
    set(TABLE_HEAD "1u, ${COUNT}u,")
    set(DESCRIPTION "${COUNT} words")
else()
    math(EXPR TABLE_WORDS "${COUNT} + 2 * ${INSN_TOTAL} + 5")
    set(TABLE_HEAD "3u, ${COUNT}u,${INSN_COUNTS}")
    set(DESCRIPTION "${COUNT} words, ${INSN_TOTAL} instructions")
endif()
set(CONTENT "/* Generated by reldyn.cmake - the table of the relocations of the module (${DESCRIPTION}), do not edit */\n#include <stdint.h>\n\n")
string(APPEND CONTENT "const uint32_t dmod_reldyn[${TABLE_WORDS}] __attribute__((section(\".got\"), used, aligned(4))) =\n{\n    ${TABLE_HEAD}\n${BODY}};\n")

# do not touch the file when nothing changed: the module is not linked again for nothing
set(OLD "")
if(EXISTS "${OUT}")
    file(READ "${OUT}" OLD)
endif()
if(NOT OLD STREQUAL CONTENT)
    file(WRITE "${OUT}" "${CONTENT}")
endif()
message(STATUS "reldyn: ${DESCRIPTION}")
