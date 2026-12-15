#define DMOD_PRIVATE
#include "dmod.h"
#include "private/dmod_ctx.h"
#include "private/dmod_vars.h"
#include "private/dmod_ldr.h"
#include "private/dmod_mgr.h"
#include "private/dmod_hlp.h"
#include "private/dmod_rmod.h"

#include <string.h>

/**
 * @brief Load header
 * 
 * @param Context Context to load header to
 * 
 * @return True if header was loaded successfully, false otherwise
 */
bool Dmod_Ldr_LoadHeader( Dmod_Context_t* Context )
{
    if( Context == NULL )
    {
        return false;
    }

    // Check signature
    Dmod_ModuleHeader_t* header = (Dmod_ModuleHeader_t*)Context->Data;
    if( header->Signature != DMOD_HEADER_SIGNATURE )
    {
        DMOD_LOG_ERROR("Cannot load header - invalid signature: 0x%08x\n", header->Signature);
        return false;
    }
    Dmod_Event_ModuleLoadingInProgress( header->Name, 80 );

    // Check version
    if( !Dmod_SystemCrossplatformMode && !DMOD_COMPATIBLE_VERSION(header->DmodVersion) )
    {
        DMOD_LOG_ERROR("Cannot load header - incompatible version: 0x%08X != 0x%08X "DMOD_VERSION_STRING"\n", header->Version, (uint32_t)DMOD_VERSION );
        return false;
    }

    // check header size
    if( header->HeaderSize != sizeof( Dmod_ModuleHeader_t ) )
    {
        DMOD_LOG_ERROR("Cannot load header - invalid header size: %d != %d\n", header->HeaderSize, sizeof( Dmod_ModuleHeader_t ) );
        return false;
    }

    if( header->PointerSize != sizeof(uint32_t) && header->PointerSize != sizeof(uint64_t) )
    {
        DMOD_LOG_ERROR("Cannot load header - invalid pointer size: %d\n", header->PointerSize );
        return false;
    }

    // Check architecture
    if( !Dmod_SystemCrossplatformMode && strcmp( header->Arch, DMOD_ARCH ) != 0 )
    {
        DMOD_LOG_ERROR("Cannot load header - invalid architecture: %s != %s\n", header->Arch, DMOD_ARCH);
        return false;
    }

    // Check target cpu 
    if( !Dmod_SystemCrossplatformMode && header->CpuName[0] != 0 && strcmp( header->CpuName, DMOD_CPU_NAME ) != 0 )
    {
        DMOD_LOG_ERROR("Cannot load header - invalid target cpu: %s != %s\n", header->CpuName, DMOD_CPU_NAME);
        return false;
    }

    // Check name
    if( strlen( header->Name ) > DMOD_MAX_MODULE_NAME_LENGTH )
    {
        DMOD_LOG_ERROR("Cannot load header - The given name is too long: %s\n", header->Name);
        return false;
    }

    switch( header->ModuleType )
    {
        case Dmod_ModuleType_Library:
            if( header->Init.Ptr == NULL || header->Deinit.Ptr == NULL )
            {
                DMOD_LOG_ERROR("Cannot load header - missing Init or Deinit function\n");
                return false;
            }
            if(Dmod_Mgr_IsLoaded(header->Name))
            {
                DMOD_LOG_ERROR("Cannot load header - module already loaded: %s\n", header->Name);
                return false;
            }
            break;
        case Dmod_ModuleType_Application:
            if( header->Main.Ptr == NULL )
            {
                DMOD_LOG_ERROR("Cannot load header - missing Main function\n");
                return false;
            }
            break;
        default:
            DMOD_LOG_ERROR("Cannot load header - invalid module type: %d\n", header->ModuleType);
            return false;
    }

    if(Dmod_Hlp_InitPointer(Context, (void**)&header->Footer, "Footer") == false)
    {
        DMOD_LOG_ERROR("Cannot load header of module '%s' - cannot initialize footer pointer\n", header->Name);
        return false;
    }

    if( !Dmod_Hlp_InitPointer(Context, (void**)&header->License, "License") )
    {
        DMOD_LOG_ERROR("Cannot load header of module '%s' - cannot initialize license pointer\n", header->Name);
        return false;
    }
    Dmod_License_t* license = (Dmod_License_t*)header->License.Ptr;
    if(license != NULL && !Dmod_Hlp_InitPointer(Context, (void**)&license->Text, "License Text"))
    {
        DMOD_LOG_ERROR("Cannot load header of module '%s' - cannot initialize license text pointer\n", header->Name);
        return false;
    }

    Context->Header = header;

    bool result = Dmod_Hlp_InitCodePointer( Context, (void**)&header->Preinit,  "Preinit"    )
               && Dmod_Hlp_InitCodePointer( Context, (void**)&header->Init,     "Init"       ) 
               && Dmod_Hlp_InitCodePointer( Context, (void**)&header->Main,     "Main"       ) 
               && Dmod_Hlp_InitCodePointer( Context, (void**)&header->Deinit,   "Deinit"     )
               && Dmod_Hlp_InitCodePointer( Context, (void**)&header->Signal,   "Signal"     );
               ;
    Dmod_Event_ModuleLoadingInProgress( Dmod_Context_GetModuleName(Context), 85 );
    return result;
}

/**
 * @brief Load footer
 * 
 * @param Context Context to load footer to
 * 
 * @return True if footer was loaded successfully, false otherwise
 */
bool Dmod_Ldr_LoadFooter( Dmod_Context_t* Context )
{
    if( Context == NULL )
    {
        return false;
    }

    if( Context->Header == NULL )
    {
        DMOD_LOG_ERROR("Cannot load footer - missing header\n");
        return false;
    }

    Dmod_ModuleFooter_t* footer = Context->Header->Footer.Ptr;
    
    if( footer->Header.SectionStart != 0 || footer->Header.SectionSize != sizeof( Dmod_ModuleHeader_t ) )
    {
        DMOD_LOG_ERROR("Cannot load footer - invalid header section\n");
        return false;
    }

    Context->Footer = footer;
    Dmod_Event_ModuleLoadingInProgress( Dmod_Context_GetModuleName(Context), 88 );

    return true;
}

/**
 * @brief Load output in crossplatform mode
 * 
 * @param Context Context to load output to
 * 
 * @return True if output was loaded successfully, false otherwise
 */
static bool LoadOutput_Crossplatform( Dmod_Context_t* Context )
{
    Dmod_ModuleFooter_t* footer = Context->Footer;
    Dmod_ModuleSection_t* output = &footer->Outputs;

    Dmod_OutputsSectionCross_t* outputSection = Context->Data + output->SectionStart;
    size_t numberOfEntries = output->SectionSize / sizeof( outputSection->Entries[0] );
    if( numberOfEntries == 0 )
    {
        DMOD_LOG_ERROR("Cannot load output - Invalid output's sections size\n");
        return false;
    }

    for(size_t i = 0; i < numberOfEntries; i++)
    {
        const char* entrySignature = Dmod_Hlp_GetPointerCP( Context, outputSection->Entries[i], "Output Entry" );
        if( outputSection->Entries[i] == 0 )
        {
            DMOD_LOG_WARN("Empty output entry at index: %d\n", i);
        }
        else if( entrySignature == NULL )
        {
            DMOD_LOG_ERROR("Cannot load output - cannot initialize output entry at index %d\n", i);
            return false;
        }
        else
        {
            if(!Dmod_ApiSignature_IsValid( entrySignature ))
            {
                DMOD_LOG_ERROR("Cannot load output - Invalid output entry signature\n");
                return false;
            }
        }
    }

    Context->Outputs.OutputSectionCross = outputSection;
    Context->Outputs.SectionSize        = output->SectionSize;
    Context->Outputs.ApiType            = Dmod_ApiType_Output;
    Context->Outputs.Crossplatform      = true;

    return true;
}

/**
 * @brief Load output
 * 
 * @param Context Context to load output to
 * 
 * @return True if output was loaded successfully, false otherwise
 */
bool Dmod_Ldr_LoadOutput( Dmod_Context_t* Context )
{
    if( Context == NULL )
    {
        return false;
    }

    if( Context->Footer == NULL )
    {
        DMOD_LOG_ERROR("Cannot load output - missing footer\n");
        return false;
    }

    if(Context->Header->PointerSize != sizeof(void*))
    {
        if(Dmod_SystemCrossplatformMode)
        {
            DMOD_LOG_INFO("Crossplatform mode enabled for output loading\n");
            return LoadOutput_Crossplatform( Context );
        }
        else 
        {
            DMOD_LOG_ERROR("Cannot load output - pointer size mismatch\n");
            return false;
        }
    }

    Dmod_ModuleFooter_t* footer = Context->Footer;
    Dmod_ModuleSection_t* output = &footer->Outputs;

    if( output->SectionStart == 0 || output->SectionSize == 0 )
    {
        /* A module without outputs - as LoadInput does for one without
         * inputs, the API is set up empty: left as it was allocated, the
         * context's garbage would decide whether it is "cross-platform"
         * and whether its API can be connected */
        Context->Outputs.OutputSection  = NULL;
        Context->Outputs.SectionSize    = 0;
        Context->Outputs.ApiType        = Dmod_ApiType_Output;
        Context->Outputs.Crossplatform  = false;

        DMOD_LOG_VERBOSE("No outputs to load\n");
        return true;
    }

    if( output->SectionStart + output->SectionSize > Context->Size )
    {
        DMOD_LOG_ERROR("Cannot load output - output section out of bounds\n");
        return false;
    }

    Dmod_OutputsSection_t* outputSection = Context->Data + output->SectionStart;
    size_t numberOfEntries = output->SectionSize / sizeof( outputSection->Entries[0] );
    if( numberOfEntries == 0 )
    {
        DMOD_LOG_ERROR("Cannot load output - Invalid output's sections size\n");
        return false;
    }

    for(size_t i = 0; i < numberOfEntries; i++)
    {
        if( !Dmod_Hlp_InitPointer( Context, &outputSection->Entries[i], "Output Entry" ) )
        {
            DMOD_LOG_ERROR("Cannot load output - cannot initialize output entry at index %d\n", i);
            return false;
        }
        else if( outputSection->Entries[i] == NULL )
        {
            DMOD_LOG_WARN("Empty output entry at index: %d\n", i);
        }
        else
        {
            const char* entrySignature = outputSection->Entries[i];
            if(!Dmod_ApiSignature_IsValid( entrySignature ))
            {
                DMOD_LOG_ERROR("Cannot load output - Invalid output entry signature: '%s'\n", entrySignature);
                return false;
            }
        }
    }

    Context->Outputs.OutputSection      = outputSection;
    Context->Outputs.SectionSize        = output->SectionSize;
    Context->Outputs.ApiType            = Dmod_ApiType_Output;
    Context->Outputs.Crossplatform      = false;

    Dmod_Event_ModuleLoadingInProgress( Dmod_Context_GetModuleName(Context), 90 );

    return true;
}

/**
 * @brief Load input in crossplatform mode
 * 
 * @param Context Context to load input to
 * 
 * @return True if input was loaded successfully, false otherwise
 */
static bool LoadInput_Crossplatform( Dmod_Context_t* Context )
{
    Dmod_ModuleFooter_t* footer = Context->Footer;
    Dmod_ModuleSection_t* input = &footer->Inputs;

    Dmod_InputsSectionCross_t* inputSection = Context->Data + input->SectionStart;
    size_t numberOfEntries = input->SectionSize / sizeof( inputSection->Entries[0] );
    if( numberOfEntries == 0 )
    {
        DMOD_LOG_ERROR("Cannot load input - Invalid input's sections size\n");
        return false;
    }

    for(size_t i = 0; i < numberOfEntries; i++)
    {
        const char* signature = Dmod_Hlp_GetPointerCP( Context, inputSection->Entries[i].Signature, "Input Signature" );
        void* function = Dmod_Hlp_GetPointerCP( Context, inputSection->Entries[i].Function, "Input Function" );
        if( (inputSection->Entries[i].Signature != 0 && signature == NULL)
         || (inputSection->Entries[i].Function != 0 && function == NULL) )
        {
            DMOD_LOG_ERROR("Cannot load input - cannot initialize input entry at index %d\n", i);
            return false;
        }
        else if(!Dmod_ApiSignature_IsValid(signature))
        {
            DMOD_LOG_ERROR("Cannot load input - Invalid input entry signature: %s\n", signature);
            return false;
        }
    }

    Context->Inputs.InputSectionCross   = inputSection;
    Context->Inputs.SectionSize         = input->SectionSize;
    Context->Inputs.ApiType             = Dmod_ApiType_Input;
    Context->Inputs.Crossplatform       = true;

    return true;
}

/**
 * @brief Load input
 * 
 * @param Context Context to load input to
 * 
 * @return True if input was loaded successfully, false otherwise
 */
bool Dmod_Ldr_LoadInput( Dmod_Context_t* Context )
{
    if( Context == NULL )
    {
        return false;
    }

    if( Context->Footer == NULL )
    {
        DMOD_LOG_ERROR("Cannot load input - missing footer\n");
        return false;
    }

    Dmod_ModuleFooter_t* footer = Context->Footer;
    Dmod_ModuleSection_t* input = &footer->Inputs;

    if( input->SectionStart == 0 || input->SectionSize == 0 )
    {
        Context->Inputs.InputSection = NULL;
        Context->Inputs.SectionSize  = 0;
        Context->Inputs.ApiType      = Dmod_ApiType_Input;
        Context->Inputs.Crossplatform= false;
        
        DMOD_LOG_VERBOSE("No inputs to load\n");
        if( Context->Header->Init.Ptr == NULL && Context->Header->Main.Ptr == NULL && Context->Header->Deinit.Ptr == NULL )
        {
            DMOD_LOG_ERROR("No inputs to load and no functions to call\n");
            return false;
        }
        else 
        {
            return true;
        }
    }

    if(Context->Header->PointerSize != sizeof(void*))
    {
        if(Dmod_SystemCrossplatformMode)
        {
            DMOD_LOG_INFO("Crossplatform mode enabled for input loading\n");
            return LoadInput_Crossplatform( Context );
        }
        else 
        {
            DMOD_LOG_ERROR("Cannot load input - pointer size mismatch\n");
            return false;
        }
    }

    if( input->SectionStart + input->SectionSize > Context->Size )
    {
        DMOD_LOG_ERROR("Cannot load input - input section out of bounds\n");
        return false;
    }

    Dmod_InputsSection_t* inputSection = Context->Data + input->SectionStart;
    size_t numberOfEntries = input->SectionSize / sizeof( inputSection->Entries[0] );
    if( numberOfEntries == 0 )
    {
        DMOD_LOG_ERROR("Cannot load input - Invalid input's sections size\n");
        return false;
    }

    for(size_t i = 0; i < numberOfEntries; i++)
    {
        if( inputSection->Entries[i].Function == NULL )
        {
            DMOD_LOG_WARN("Empty input entry at index: %d\n", i);
            continue;
        }
        else 
        {
            if( !Dmod_Hlp_InitPointer( Context, (void**)&inputSection->Entries[i].Signature, "Input Signature" ) 
             || !Dmod_Hlp_InitCodePointer( Context, (void**)&inputSection->Entries[i].Function , "Input Function"  ) 
                )
            {
                DMOD_LOG_ERROR("Cannot load input - cannot initialize input entry at index %d\n", i);
                return false;
            }
            else if(!Dmod_ApiSignature_IsValid(inputSection->Entries[i].Signature))
            {
                DMOD_LOG_ERROR("Cannot load input - Invalid input entry signature: %s\n", inputSection->Entries[i].Signature);
                return false;
            }
        }
    }

    Context->Inputs.InputSection    = inputSection;
    Context->Inputs.SectionSize     = input->SectionSize;
    Context->Inputs.ApiType         = Dmod_ApiType_Input;
    Context->Inputs.Crossplatform   = false;

    Dmod_Event_ModuleLoadingInProgress( Dmod_Context_GetModuleName(Context), 90 );

    return true;
}

/**
 * @brief Load got section in crossplatform mode
 * 
 * @param Context Context to load got to
 * 
 * @return True if got was loaded successfully, false otherwise
 */
static bool LoadGot_Crossplatform( Dmod_Context_t* Context )
{
    Dmod_ModuleFooter_t* footer = Context->Footer;
    Dmod_ModuleSection_t* got = &footer->Got;

    Dmod_GotSectionCross_t* gotSection = Context->Data + got->SectionStart;
    size_t numberOfEntries = got->SectionSize / sizeof( gotSection->Entries[0] );

    for(size_t i = 0; i < numberOfEntries; i++)
    {
        if( gotSection->Entries[i] != 0 && Dmod_Hlp_GetPointerCP( Context, gotSection->Entries[i], "GOT Entry" ) == NULL )
        {
            DMOD_LOG_ERROR("Cannot load got - cannot initialize got entry at index %d\n", i);
            return false;
        }
    }

    Dmod_Event_ModuleLoadingInProgress( Dmod_Context_GetModuleName(Context), 95 );

    return true;
}

#ifdef DMOD_USE_RELDYN
/** The instructions that hold a part of an absolute address (the table of DMOD_RELDYN_MAGIC_RISCV, see docs/reldyn.md) */
typedef enum
{
    Reldyn_Insn_RiscvHi20,                      /* lui: bits 31..12 of the address, rounded up when its low 12 bits are negative */
    Reldyn_Insn_RiscvLo12I,                     /* addi, a load, jalr (I-type): the low 12 bits in bits 31..20 */
    Reldyn_Insn_RiscvLo12S,                     /* a store (S-type): the low 12 bits in bits 31..25 and 11..7 */

    Reldyn_Insn_Count
} Reldyn_Insn_t;

/** Where the parts of the table of the relocations are in the section .got (indexes of its words) */
typedef struct
{
    bool   HasMagic;                            /* false: a module of the first format, the whole section is the offsets */
    size_t TableFirst;                          /* the magic; the words before it and from TableEnd on are entries of the GOT */
    size_t TableEnd;
    size_t WordsFirst;                          /* the offsets of the words that hold an address */
    size_t WordsEnd;
    size_t InsnFirst[Reldyn_Insn_Count];        /* the pairs (offset of the instruction, the address in it as linked) of each kind */
    size_t InsnEnd[Reldyn_Insn_Count];
} Reldyn_Table_t;

/**
 * @brief Reads the counts that follow the magic at Index, when they fit into the section
 *
 * @return true when a table starts at Index
 */
static bool Reldyn_ReadTable( const Dmod_GotSection_t* GotSection, size_t NumberOfEntries, size_t Index, Reldyn_Table_t* Table )
{
    size_t magic = (size_t)GotSection->Entries[Index];
    size_t kinds = ( magic == DMOD_RELDYN_MAGIC_RISCV ) ? Reldyn_Insn_Count : 0;
    if( ( magic != DMOD_RELDYN_MAGIC && magic != DMOD_RELDYN_MAGIC_RISCV ) || Index + 2 + kinds > NumberOfEntries )
    {
        return false;
    }

    size_t next = Index + 2 + kinds;            /* behind the counts */
    size_t remaining = NumberOfEntries - next;
    size_t words = (size_t)GotSection->Entries[Index + 1];
    if( words > remaining )
    {
        return false;
    }
    Table->WordsFirst = next;
    Table->WordsEnd   = next + words;
    next      += words;
    remaining -= words;
    for(size_t kind = 0; kind < Reldyn_Insn_Count; kind++)
    {
        size_t pairs = ( kind < kinds ) ? (size_t)GotSection->Entries[Index + 2 + kind] : 0;
        if( pairs > remaining / 2 )
        {
            return false;
        }
        Table->InsnFirst[kind] = next;
        Table->InsnEnd[kind]   = next + 2 * pairs;
        next      += 2 * pairs;
        remaining -= 2 * pairs;
    }
    Table->HasMagic   = true;
    Table->TableFirst = Index;
    Table->TableEnd   = next;
    return true;
}

/**
 * @brief Finds the table of the relocations among the entries of the GOT: the first magic whose counts fit into the section
 */
static void Reldyn_FindTable( const Dmod_GotSection_t* GotSection, size_t NumberOfEntries, Reldyn_Table_t* Table )
{
    memset( Table, 0, sizeof( *Table ) );
    for(size_t i = 0; i < NumberOfEntries; i++)
    {
        if( Reldyn_ReadTable( GotSection, NumberOfEntries, i, Table ) )
        {
            return;
        }
    }
    memset( Table, 0, sizeof( *Table ) );       /* (a partial read) */
    Table->TableEnd = NumberOfEntries;          /* no magic: the first format, all of the section is the offsets of the words */
    Table->WordsEnd = NumberOfEntries;
    for(size_t kind = 0; kind < Reldyn_Insn_Count; kind++)
    {
        Table->InsnFirst[kind] = NumberOfEntries;
        Table->InsnEnd[kind]   = NumberOfEntries;
    }
}

/**
 * @brief Checks the offsets of the words that hold an address before any word of the module is changed
 *
 * Every offset is of a whole word that lies before the .got section, and the offsets ascend (reldyn.cmake sorts them). A table without
 * the magic (a module of the first format) must be the whole section: there the order is the only thing that tells the table from the
 * entries of the GOT that the linker made. A package built while the two shared the section without the magic (2 November 2026) has
 * such entries - addresses, not offsets - and loading it would add the address of the load to words of its code and leave the entries
 * unrelocated (a jump to an address linked at zero). It is refused: the module has to be built again.
 *
 * @return true when the table can be applied
 */
static bool Reldyn_TableIsValid( Dmod_Context_t* Context, const Dmod_GotSection_t* GotSection, size_t First, size_t End, size_t GotStart )
{
    for(size_t i = First; i < End; i++)
    {
        size_t offset = (size_t)GotSection->Entries[i];
        if( offset % sizeof(size_t) != 0 || offset + sizeof(size_t) > GotStart )
        {
            DMOD_LOG_ERROR("Cannot load module '%s' - invalid relocation at index %d: offset 0x%08X\n",
                Dmod_Context_GetModuleName(Context), (int)i, (unsigned)offset);
            return false;
        }
        if( i > First && offset <= (size_t)GotSection->Entries[i - 1] )
        {
            DMOD_LOG_ERROR("Cannot load module '%s' - its relocation table is not in order at index %d (an entry of the GOT in a table "
                "without the magic): rebuild the module with the current DMOD\n", Dmod_Context_GetModuleName(Context), (int)i);
            return false;
        }
    }
    return true;
}

/** An instruction of the module (32 bits, aligned to 2 bytes only: the compressed instructions of the RISC-V; little endian) */
static uint32_t Reldyn_ReadInsn( const uint8_t* Address )
{
    uint32_t insn;
    memcpy( &insn, Address, sizeof( insn ) );
    return insn;
}

/** Does the major opcode (bits 6..0) of Insn take the part of an address of the Kind */
static bool Reldyn_InsnFits( Reldyn_Insn_t Kind, uint32_t Insn )
{
    uint32_t opcode = Insn & 0x7Fu;
    switch( Kind )
    {
        case Reldyn_Insn_RiscvHi20:  return opcode == 0x37u;                                         /* LUI */
        case Reldyn_Insn_RiscvLo12I: return opcode == 0x13u || opcode == 0x03u || opcode == 0x07u    /* OP-IMM, LOAD, LOAD-FP */
                                         || opcode == 0x67u;                                         /* JALR */
        case Reldyn_Insn_RiscvLo12S: return opcode == 0x23u || opcode == 0x27u;                      /* STORE, STORE-FP */
        default:                     return false;
    }
}

/** Insn with the part of Address that the Kind holds in place of the one it was linked with */
static uint32_t Reldyn_PatchInsn( Reldyn_Insn_t Kind, uint32_t Insn, uint32_t Address )
{
    switch( Kind )
    {
        case Reldyn_Insn_RiscvHi20:  return ( Insn & 0x00000FFFu ) | ( ( Address + 0x800u ) & 0xFFFFF000u );
        case Reldyn_Insn_RiscvLo12I: return ( Insn & 0x000FFFFFu ) | ( ( Address & 0xFFFu ) << 20 );
        case Reldyn_Insn_RiscvLo12S: return ( Insn & 0x01FFF07Fu ) | ( ( ( Address >> 5 ) & 0x7Fu ) << 25 ) | ( ( Address & 0x1Fu ) << 7 );
        default:                     return Insn;
    }
}

/**
 * @brief Checks the pairs of the instructions before any word of the module is changed: each is a whole instruction of the code before
 *        the section .got, of the kind that the table says (its opcode), the address it holds is in the module, the offsets ascend
 *
 * @return true when the pairs can be applied
 */
static bool Reldyn_InsnAreValid( Dmod_Context_t* Context, const Dmod_GotSection_t* GotSection, const Reldyn_Table_t* Table, size_t GotStart )
{
    for(size_t kind = 0; kind < Reldyn_Insn_Count; kind++)
    {
        for(size_t i = Table->InsnFirst[kind]; i < Table->InsnEnd[kind]; i += 2)
        {
            size_t offset = (size_t)GotSection->Entries[i];
            size_t target = (size_t)GotSection->Entries[i + 1];
            bool inOrder = i == Table->InsnFirst[kind] || offset > (size_t)GotSection->Entries[i - 2];
            if( offset % 2 != 0 || offset + sizeof(uint32_t) > GotStart || target > Context->Size || !inOrder
             || !Reldyn_InsnFits( (Reldyn_Insn_t)kind, Reldyn_ReadInsn( (const uint8_t*)Context->Data + offset ) ) )
            {
                DMOD_LOG_ERROR("Cannot load module '%s' - invalid relocation of an instruction (kind %d) at index %d: offset 0x%08X, "
                    "address 0x%08X\n", Dmod_Context_GetModuleName(Context), (int)kind, (int)i, (unsigned)offset, (unsigned)target);
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Applies the table of the relocations that the section .got has (see docs/reldyn.md)
 *
 * The section is not (only) a GOT but has the table: the magic, the counts, the offsets of the words in the module that hold an
 * address and (DMOD_RELDYN_MAGIC_RISCV) the instructions that hold a part of one. Each of those addresses gets the address of the
 * load added. The rest of the section are the entries of the GOT that the linker made (the addresses that the code loads through it):
 * the same is added to them. An address of the code gets the one that the code is executed from (Dmod_Hlp_CodeAddress). A section
 * without the magic (a module built before it) is the table of the words only. Everything is checked before anything is changed.
 *
 * @return true when the module is relocated
 */
static bool Reldyn_Apply( Dmod_Context_t* Context, Dmod_GotSection_t* GotSection, size_t NumberOfEntries )
{
    Dmod_ModuleFooter_t* footer = Context->Footer;
    size_t dataBase  = (size_t)Context->Data;
    size_t codeBase  = (size_t)Dmod_Hlp_CodeAddress( Context->Data );
    size_t textStart = footer->Text.SectionStart;
    size_t textEnd   = footer->Text.SectionStart + footer->Text.SectionSize;
    Reldyn_Table_t table;

    Reldyn_FindTable( GotSection, NumberOfEntries, &table );
    if( !Reldyn_TableIsValid( Context, GotSection, table.WordsFirst, table.WordsEnd, footer->Got.SectionStart )
     || !Reldyn_InsnAreValid( Context, GotSection, &table, footer->Got.SectionStart ) )
    {
        return false;
    }
    for(size_t i = table.WordsFirst; i < table.WordsEnd; i++)
    {
        size_t* word = (size_t*)( Context->Data + (size_t)GotSection->Entries[i] );
        *word += ( *word >= textStart && *word < textEnd ) ? codeBase : dataBase;
    }
    for(size_t kind = 0; kind < Reldyn_Insn_Count; kind++)
    {
        for(size_t i = table.InsnFirst[kind]; i < table.InsnEnd[kind]; i += 2)
        {
            uint8_t* place  = (uint8_t*)Context->Data + (size_t)GotSection->Entries[i];
            size_t   target = (size_t)GotSection->Entries[i + 1];
            size_t   address = target + ( ( target >= textStart && target < textEnd ) ? codeBase : dataBase );
            uint32_t insn = Reldyn_PatchInsn( (Reldyn_Insn_t)kind, Reldyn_ReadInsn( place ), (uint32_t)address );
            memcpy( place, &insn, sizeof( insn ) );
        }
    }
    for(size_t i = 0; table.HasMagic && i < NumberOfEntries; i++)
    {
        if( i < table.TableFirst || i >= table.TableEnd )
        {
            size_t* slot = (size_t*)&GotSection->Entries[i];
            *slot += ( *slot >= textStart && *slot < textEnd ) ? codeBase : dataBase;
        }
    }
    return true;
}
#endif

/**
 * @brief Load got section
 * 
 * @param Context Context to load got to
 * 
 * @return True if got was loaded successfully, false otherwise
 */
bool Dmod_Ldr_LoadGot( Dmod_Context_t* Context )
{
    if( Context == NULL )
    {
        return false;
    }

    if( Context->Footer == NULL )
    {
        DMOD_LOG_ERROR("Cannot load got - missing footer\n");
        return false;
    }

    if(Context->Header->PointerSize != sizeof(void*))
    {
        if(Dmod_SystemCrossplatformMode)
        {
            DMOD_LOG_INFO("Crossplatform mode enabled for got loading\n");
            return LoadGot_Crossplatform( Context );
        }
        else 
        {
            DMOD_LOG_ERROR("Cannot load got - pointer size mismatch\n");
            return false;
        }
    }

    Dmod_ModuleFooter_t* footer = Context->Footer;
    Dmod_ModuleSection_t* got = &footer->Got;

    if( got->SectionStart == 0 || got->SectionSize == 0 )
    {
#ifdef DMOD_USE_RELDYN
        /* Even a module without relocations has a magic/count table. Older
           Xtensa packages have an empty GOT and still contain absolute
           addresses linked at zero: running one would fault the whole system. */
        DMOD_LOG_ERROR("Cannot load module '%s' - missing relocation table; rebuild it with DMOD_USE_RELDYN\n",
            Dmod_Context_GetModuleName(Context));
        return false;
#else
        DMOD_LOG_VERBOSE("No got to load\n");
        return true;
#endif
    }

    if( got->SectionStart + got->SectionSize > Context->Size )
    {
        DMOD_LOG_ERROR("Cannot load got - got section out of bounds\n");
        return false;
    }

    Dmod_GotSection_t* gotSection = Context->Data + got->SectionStart;
    size_t numberOfEntries = got->SectionSize / sizeof( gotSection->Entries[0] );

#ifdef DMOD_USE_RELDYN
    if( !Reldyn_Apply( Context, gotSection, numberOfEntries ) )
    {
        return false;
    }
#else
    for(size_t i = 0; i < numberOfEntries; i++)
    {
        gotSection->Entries[i] += (size_t)Context->Data;
    }
#endif

    Dmod_Event_ModuleLoadingInProgress( Dmod_Context_GetModuleName(Context), 95 );

    return true;
}

/**
 * @brief Load bss section
 * 
 * @param Context Context to load bss to
 * 
 * @return True if bss was loaded successfully, false otherwise
 */
bool Dmod_Ldr_LoadBss( Dmod_Context_t* Context )
{
    if( Context == NULL )
    {
        return false;
    }

    if( Context->Footer == NULL )
    {
        DMOD_LOG_ERROR("Cannot load bss - missing footer\n");
        return false;
    }

    Dmod_ModuleFooter_t* footer = Context->Footer;
    Dmod_ModuleSection_t* bss = &footer->Bss;

    if( bss->SectionStart == 0 || bss->SectionSize == 0 )
    {
        DMOD_LOG_VERBOSE("No bss to load\n");
        return true;
    }

    if( bss->SectionStart + bss->SectionSize > Context->Size )
    {
        DMOD_LOG_ERROR("Cannot load bss - bss section out of bounds\n");
        return false;
    }

    memset( Context->Data + bss->SectionStart, 0, bss->SectionSize );

    Dmod_Event_ModuleLoadingInProgress( Dmod_Context_GetModuleName(Context), 97 );

    return true;
}

/**
 * @brief Load module
 * 
 * @param Context Context to load
 * 
 * @return True if module was loaded successfully, false otherwise
 */
bool Dmod_Ldr_Load( Dmod_Context_t* Context )
{
    if( Context == NULL )
    {
        return false;
    }

    if( !Dmod_Ldr_LoadHeader( Context )
     || !Dmod_Ldr_LoadFooter( Context )
     || !Dmod_Ldr_LoadOutput( Context )
     || !Dmod_Ldr_LoadInput( Context )
     || !Dmod_Ldr_LoadGot( Context )
     || !Dmod_Ldr_LoadBss( Context ) )
    {
        return false;
    }

    /* The module is in place and relocated: what was written must reach
     * the instruction fetch before any of it runs */
    Dmod_SyncCode( Context->Data, Context->Size );

    return Dmod_RMod_ReadRequiredModules( Context );
}
