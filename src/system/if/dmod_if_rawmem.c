/**
 * MIT License
 * 
 * Copyright (c) 2023 [Your Name or Your Organization]
 * 
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * 
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 * 
 * @brief Raw memory interface for DMOD SAL
 * @date 2024-12-20
 * This file contains the system abstraction layer (SAL) for DMOD
 * 
 * @file dmod_if_rawmem.c
 * 
 */

#include <string.h>
#include "dmod_sal.h"

//==============================================================================
//                              MOCK MEMORY CONFIGURATION
//==============================================================================

#ifdef DMOD_MEMORY_MOCK_ENABLED
#ifndef DMOD_MEMORY_MOCK_COUNT
#   define DMOD_MEMORY_MOCK_COUNT 1
#endif

#ifndef DMOD_MAX_MOCK_MEMORY_REGIONS
#   define DMOD_MAX_MOCK_MEMORY_REGIONS 5
#endif

typedef struct {
    void* file;
    Dmod_FileSize_t size;
    uintptr_t address;
    bool initialized;
} Dmod_MockMemoryRegion_t;

static Dmod_MockMemoryRegion_t g_MockMemoryRegions[DMOD_MAX_MOCK_MEMORY_REGIONS] = {0};
static bool g_MockMemoryInitialized = false;

static void Dmod_InitMockMemory(void)
{
    if (g_MockMemoryInitialized) 
    {
        return;
    }
    g_MockMemoryInitialized = true;

#define INIT_MOCK_REGION(index, addr_macro, file_macro) \
    do { \
        if (index < DMOD_MEMORY_MOCK_COUNT) { \
            g_MockMemoryRegions[index].address = addr_macro; \
            g_MockMemoryRegions[index].file = Dmod_FileOpen(file_macro, "r+b"); \
            if (g_MockMemoryRegions[index].file != NULL) { \
                g_MockMemoryRegions[index].size = Dmod_FileSize(g_MockMemoryRegions[index].file); \
                g_MockMemoryRegions[index].initialized = \
                    g_MockMemoryRegions[index].size > 0; \
                DMOD_LOG_INFO("Mock memory region %d: address=0x%lx, size=%llu, file=%s\n", \
                    index, (unsigned long)g_MockMemoryRegions[index].address, \
                    (unsigned long long)g_MockMemoryRegions[index].size, file_macro); \
            } else { \
                DMOD_LOG_ERROR("Failed to open mock memory file: %s\n", file_macro); \
            } \
        } \
    } while(0)

#ifdef DMOD_MEMORY_MOCK_ADDRESS_0
    INIT_MOCK_REGION(0, DMOD_MEMORY_MOCK_ADDRESS_0, DMOD_MEMORY_MOCK_FILE_0);
#endif
#ifdef DMOD_MEMORY_MOCK_ADDRESS_1
    INIT_MOCK_REGION(1, DMOD_MEMORY_MOCK_ADDRESS_1, DMOD_MEMORY_MOCK_FILE_1);
#endif
#ifdef DMOD_MEMORY_MOCK_ADDRESS_2
    INIT_MOCK_REGION(2, DMOD_MEMORY_MOCK_ADDRESS_2, DMOD_MEMORY_MOCK_FILE_2);
#endif
#ifdef DMOD_MEMORY_MOCK_ADDRESS_3
    INIT_MOCK_REGION(3, DMOD_MEMORY_MOCK_ADDRESS_3, DMOD_MEMORY_MOCK_FILE_3);
#endif
#ifdef DMOD_MEMORY_MOCK_ADDRESS_4
    INIT_MOCK_REGION(4, DMOD_MEMORY_MOCK_ADDRESS_4, DMOD_MEMORY_MOCK_FILE_4);
#endif

#undef INIT_MOCK_REGION
}

static Dmod_MockMemoryRegion_t* Dmod_FindMockMemoryRegion(uintptr_t Address)
{
    for (int i = 0; i < DMOD_MEMORY_MOCK_COUNT && i < DMOD_MAX_MOCK_MEMORY_REGIONS; i++)
    {
        if (g_MockMemoryRegions[i].initialized
            && g_MockMemoryRegions[i].file != NULL
            && Address >= g_MockMemoryRegions[i].address)
        {
            Dmod_FileSize_t offset = (Dmod_FileSize_t)(Address - g_MockMemoryRegions[i].address);
            if( offset < g_MockMemoryRegions[i].size )
            {
                return &g_MockMemoryRegions[i];
            }
        }
    }
    return NULL;
}

#endif

//==============================================================================
//                              FUNCTIONS DECLARATIONS
//==============================================================================

/**
 * @brief Read memory from a specified address
 * 
 * @param Address Memory address to read from
 * @param Buffer Buffer to store the read data
 * @param Size Number of bytes to read
 * 
 * @return Number of bytes successfully read
 */
DMOD_INPUT_WEAK_API_DECLARATION(Dmod, 1.0, size_t, _ReadMemory, ( uintptr_t Address, void* Buffer, size_t Size ))
{
    if (Buffer == NULL || Size == 0) 
    {
        return 0;
    }

#ifdef DMOD_MEMORY_MOCK_ENABLED
    Dmod_InitMockMemory();
    
    Dmod_MockMemoryRegion_t* region = Dmod_FindMockMemoryRegion(Address);
    if (region != NULL)
    {
        Dmod_FileSize_t offset = (Dmod_FileSize_t)(Address - region->address);
        Dmod_FileSize_t available = region->size - offset;
        size_t toRead = available < (Dmod_FileSize_t)Size ? (size_t)available : Size;

        if( offset > INT64_MAX )
        {
            return 0;
        }
        
        // Seek to the offset in the file
        if (Dmod_FileSeek(region->file, offset, DMOD_SEEK_SET) != 0)
        {
            DMOD_LOG_ERROR("Failed to seek in mock memory file\n");
            return 0;
        }
        
        // Read from file
        size_t bytesRead = Dmod_FileRead(Buffer, 1, toRead, region->file);
        return bytesRead;
    }
#endif

    // Direct memory access
    memcpy(Buffer, (const void*)Address, Size);
    return Size;
}

/**
 * @brief Write memory to a specified address
 * 
 * @param Address Memory address to write to
 * @param Buffer Buffer containing data to write
 * @param Size Number of bytes to write
 * 
 * @return Number of bytes successfully written
 */
DMOD_INPUT_WEAK_API_DECLARATION(Dmod, 1.0, void, _SyncCode, ( const void* Address, size_t Size ))
{
    (void)Address;
    (void)Size;
#if defined(__XTENSA__)
    /* The stores are done (memw) and what the processor has fetched already is dropped (isync). The internal RAM, which the
       modules are loaded into, has no cache; a platform with a cache in front of the memory replaces this function. */
    __asm__ __volatile__("memw\n\tisync" ::: "memory");
#elif defined(__riscv)
    /* The stores are done (fence) and the instructions fetched after this see them (fence.i: the ISA's way for a hart whose
       instruction fetch is coherent with its stores). A core whose caches the ISA does not keep coherent (the L1 caches of the
       ESP32-P4) has the platform replace this function with the maintenance of the caches. */
    __asm__ __volatile__("fence rw, rw" ::: "memory");
#if defined(__riscv_zifencei)
    __asm__ __volatile__("fence.i" ::: "memory");
#endif
#else
    /* No caches to keep coherent - see dmod_sal.h */
#endif
}

DMOD_INPUT_WEAK_API_DECLARATION(Dmod, 1.0, size_t, _WriteMemory, ( uintptr_t Address, const void* Buffer, size_t Size ))
{
    if (Buffer == NULL || Size == 0) 
    {
        return 0;
    }

#ifdef DMOD_MEMORY_MOCK_ENABLED
    Dmod_InitMockMemory();
    
    Dmod_MockMemoryRegion_t* region = Dmod_FindMockMemoryRegion(Address);
    if (region != NULL)
    {
        Dmod_FileSize_t offset = (Dmod_FileSize_t)(Address - region->address);
        Dmod_FileSize_t available = region->size - offset;
        size_t toWrite = available < (Dmod_FileSize_t)Size ? (size_t)available : Size;

        if( offset > INT64_MAX )
        {
            return 0;
        }
        
        // Seek to the offset in the file
        if (Dmod_FileSeek(region->file, offset, DMOD_SEEK_SET) != 0)
        {
            DMOD_LOG_ERROR("Failed to seek in mock memory file\n");
            return 0;
        }
        
        // Write to file
        size_t bytesWritten = Dmod_FileWrite(Buffer, 1, toWrite, region->file);
        return bytesWritten;
    }
#endif

    // Direct memory access
    memcpy((void*)Address, Buffer, Size);
    return Size;
}
