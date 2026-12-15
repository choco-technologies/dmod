#define DMOD_PRIVATE
#include <gtest/gtest.h>
#include <cstring>
#include "dmod.h"
#include "private/dmod_ldr.h"
#include "private/dmod_hlp.h"

class DmodReldynTest : public ::testing::Test
{
protected:
    alignas(4096) unsigned char data[4096] = {};   // (at a page: the low 12 bits of an address in it are known)
    Dmod_ModuleHeader_t header = {};
    Dmod_ModuleFooter_t footer = {};
    Dmod_Context_t context = {};

    void SetUp() override
    {
        header.PointerSize = sizeof(void*);
        context.Signature = DMOD_CONTEXT_SIGNATURE;
        strcpy(header.Name, "memory");
        context.Header = &header;
        context.Footer = &footer;
        context.Data = data;
        context.Size = sizeof(data);
        footer.Got.SectionStart = 128;
        footer.Got.SectionSize = 2 * sizeof(size_t);
        auto table = reinterpret_cast<size_t*>(data + footer.Got.SectionStart);
        table[0] = DMOD_RELDYN_MAGIC;
        table[1] = 0;
    }
};

// The published memory 0.9 Xtensa package has a nonzero GOT offset and zero
// size. Its unrelocated print_usage pointer (0x1a4) faults the ESP32-S3.
TEST_F(DmodReldynTest, RejectsEmptyRelocationSection)
{
    footer.Got.SectionSize = 0;
    EXPECT_FALSE(Dmod_Ldr_LoadGot(&context));
}

TEST_F(DmodReldynTest, RejectsMissingRelocationSection)
{
    footer.Got = {};
    EXPECT_FALSE(Dmod_Ldr_LoadGot(&context));
}

TEST_F(DmodReldynTest, AcceptsTableWithNoRelocations)
{
    EXPECT_TRUE(Dmod_Ldr_LoadGot(&context));
}

TEST_F(DmodReldynTest, RelocatesAddressFromTable)
{
    auto table = reinterpret_cast<size_t*>(data + footer.Got.SectionStart);
    footer.Got.SectionSize = 3 * sizeof(size_t);
    table[1] = 1;
    table[2] = 32;
    auto address = reinterpret_cast<size_t*>(data + 32);
    *address = 64;
    ASSERT_TRUE(Dmod_Ldr_LoadGot(&context));
    EXPECT_EQ(*address, reinterpret_cast<size_t>(data) + 64);
}

TEST_F(DmodReldynTest, AcceptsLegacyNonemptyRelocationTable)
{
    auto table = reinterpret_cast<size_t*>(data + footer.Got.SectionStart);
    footer.Got.SectionSize = sizeof(size_t);
    table[0] = 32;
    auto address = reinterpret_cast<size_t*>(data + 32);
    *address = 64;
    ASSERT_TRUE(Dmod_Ldr_LoadGot(&context));
    EXPECT_EQ(*address, reinterpret_cast<size_t>(data) + 64);
}

// dmntp 0.4 for the ESP32-S3 (built on 2 November 2026, before the magic): two entries of the GOT that the linker made (the
// addresses 0x92c and 0xb00 of its functions) and then the table, all in .got without the magic. Taken as offsets, the entries
// would make the loader add the address of the load to two words of the code and leave the entries unrelocated: the module
// passed 0x92c to dmdhcp as a callback and the system faulted. It has to be refused, and nothing of the module changed.
TEST_F(DmodReldynTest, RejectsLegacyTableWithLinkerEntries)
{
    auto table = reinterpret_cast<size_t*>(data + footer.Got.SectionStart);
    footer.Got.SectionSize = 4 * sizeof(size_t);
    table[0] = 96;                              // a function's address (an entry of the linker's GOT)
    table[1] = 112;
    table[2] = 32;                              // the table
    table[3] = 48;
    auto code = reinterpret_cast<size_t*>(data + 96);
    auto literal = reinterpret_cast<size_t*>(data + 32);
    *code = 0x12345678;
    *literal = 64;
    EXPECT_FALSE(Dmod_Ldr_LoadGot(&context));
    EXPECT_EQ(*code, 0x12345678u);
    EXPECT_EQ(*literal, 64u);
    EXPECT_EQ(table[0], 96u);
}

TEST_F(DmodReldynTest, RejectsUnorderedTable)
{
    auto table = reinterpret_cast<size_t*>(data + footer.Got.SectionStart);
    footer.Got.SectionSize = 4 * sizeof(size_t);
    table[1] = 2;
    table[2] = 48;
    table[3] = 32;
    auto first = reinterpret_cast<size_t*>(data + 48);
    *first = 64;
    EXPECT_FALSE(Dmod_Ldr_LoadGot(&context));
    EXPECT_EQ(*first, 64u);                     // nothing was applied before the table was found wrong
}

// The current format: the entries of the linker's GOT before the magic are relocated, the table is applied
TEST_F(DmodReldynTest, RelocatesLinkerEntriesBeforeTheMagic)
{
    auto table = reinterpret_cast<size_t*>(data + footer.Got.SectionStart);
    footer.Got.SectionSize = 4 * sizeof(size_t);
    table[0] = 96;                              // an entry of the linker's GOT
    table[1] = DMOD_RELDYN_MAGIC;
    table[2] = 1;
    table[3] = 32;
    auto literal = reinterpret_cast<size_t*>(data + 32);
    *literal = 64;
    ASSERT_TRUE(Dmod_Ldr_LoadGot(&context));
    EXPECT_EQ(table[0], reinterpret_cast<size_t>(data) + 96);
    EXPECT_EQ(*literal, reinterpret_cast<size_t>(data) + 64);
}

// The RISC-V: the static libraries of the toolchain are not position independent (libgcc's __udivdi3 takes the address of __clz_tab
// with lui/addi), so the table has the instructions with a part of an absolute address too, after the words: the magic
// DMOD_RELDYN_MAGIC_RISCV, the count of the words, the counts of the pairs of each kind (lui, I-type, S-type), the words, the pairs
// (offset of the instruction, the address it was linked with). The instructions are aligned to 2 bytes only (compressed code).
class DmodReldynRiscvTest : public DmodReldynTest
{
protected:
    static constexpr size_t Lui  = 42;          // lui  a1, %hi(target)
    static constexpr size_t Addi = 46;          // addi a1, a1, %lo(target)
    static constexpr size_t Sw   = 50;          // sw   a0, %lo(target)(a1)
    static constexpr size_t Word = 64;          // a pointer in the data
    static constexpr size_t Target = 200;       // the address in them, as linked

    size_t* table = nullptr;

    static uint32_t Read( const unsigned char* Place )
    {
        uint32_t insn;
        memcpy( &insn, Place, sizeof( insn ) );
        return insn;
    }
    static void Write( unsigned char* Place, uint32_t Insn )
    {
        memcpy( Place, &Insn, sizeof( Insn ) );
    }

    void SetUp() override
    {
        DmodReldynTest::SetUp();
        Write( data + Lui,  0x000005b7u );
        Write( data + Addi, 0x00058593u );
        Write( data + Sw,   0x00a5a023u );
        *reinterpret_cast<size_t*>( data + Word ) = 16;
        table = reinterpret_cast<size_t*>( data + footer.Got.SectionStart );
        const size_t entries[] = { DMOD_RELDYN_MAGIC_RISCV, 1, 1, 1, 1, Word, Lui, Target, Addi, Target, Sw, Target };
        memcpy( table, entries, sizeof( entries ) );
        footer.Got.SectionSize = sizeof( entries );
    }
};

TEST_F(DmodReldynRiscvTest, PatchesTheAddressIntoTheInstructions)
{
    ASSERT_TRUE(Dmod_Ldr_LoadGot(&context));
    uint32_t expected = (uint32_t)( reinterpret_cast<size_t>(data) + Target );
    uint32_t hi = Read( data + Lui ) & 0xFFFFF000u;
    uint32_t addi = Read( data + Addi );
    uint32_t sw = Read( data + Sw );
    uint32_t loI = (uint32_t)( (int32_t)addi >> 20 );
    uint32_t loS = (uint32_t)( (int32_t)( sw & 0xFE000000u ) >> 20 ) | ( ( sw >> 7 ) & 0x1Fu );
    EXPECT_EQ(hi + loI, expected);
    EXPECT_EQ(hi + loS, expected);
    EXPECT_EQ(Read( data + Lui ) & 0xFFFu, 0x5b7u);                      // the register and the opcode stay
    EXPECT_EQ(addi & 0x000FFFFFu, 0x00058593u);
    EXPECT_EQ(sw & 0x01FFF07Fu, 0x00a5a023u);
    EXPECT_EQ(*reinterpret_cast<size_t*>( data + Word ), reinterpret_cast<size_t>(data) + 16);
}

// The low 12 bits of an address are signed in the instruction: the high part is rounded up when they are 0x800 or more
TEST_F(DmodReldynRiscvTest, CarriesTheSignOfTheLowPart)
{
    table[7] = table[9] = table[11] = 0x900;    // the module is at a page: the low 12 bits of the address are 0x900
    ASSERT_TRUE(Dmod_Ldr_LoadGot(&context));
    uint32_t address = (uint32_t)( reinterpret_cast<size_t>(data) + 0x900 );
    EXPECT_EQ(Read( data + Lui ) & 0xFFFFF000u, ( address & 0xFFFFF000u ) + 0x1000u);
    EXPECT_EQ((uint32_t)( (int32_t)Read( data + Addi ) >> 20 ), (uint32_t)-0x700);
}

TEST_F(DmodReldynRiscvTest, RejectsAnInstructionOfAnotherKind)
{
    table[6] = Addi;                            // the lui is said to be at the addi
    table[8] = Lui;
    EXPECT_FALSE(Dmod_Ldr_LoadGot(&context));
    EXPECT_EQ(Read( data + Addi ), 0x00058593u);                         // nothing was changed
    EXPECT_EQ(*reinterpret_cast<size_t*>( data + Word ), 16u);
}

TEST_F(DmodReldynRiscvTest, RejectsCountsBeyondTheSection)
{
    const size_t entries[] = { DMOD_RELDYN_MAGIC_RISCV, 0, 0, 0, 100 };   // 100 pairs of the S-type in a section of 5 words
    memcpy( table, entries, sizeof( entries ) );
    footer.Got.SectionSize = sizeof( entries );
    EXPECT_FALSE(Dmod_Ldr_LoadGot(&context));                            // no table: the words are taken as offsets, 3 is not one
    EXPECT_EQ(Read( data + Sw ), 0x00a5a023u);
}
