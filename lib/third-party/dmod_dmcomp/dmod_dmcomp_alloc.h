/*
 * The allocator of the deflate encoder of dmcomp in a module: there is no malloc of the standard library, so the work
 * memory of the encoder (~330 kB) comes from the heap of DMOD. Included into dmcomp_deflate.c with `-include`
 * (DMCOMP_MALLOC and DMCOMP_FREE are what the encoder allocates with).
 */
#ifndef DMOD_DMCOMP_ALLOC_H
#define DMOD_DMCOMP_ALLOC_H

#include <stddef.h>
#include "dmod.h"

static inline void* dmod_dmcomp_malloc( size_t size )
{
    return Dmod_MallocEx( size, Dmod_GetCurrentAllocatorName() );
}

static inline void dmod_dmcomp_free( void* pointer )
{
    Dmod_FreeEx( pointer, false );
}

#define DMCOMP_MALLOC   dmod_dmcomp_malloc
#define DMCOMP_FREE     dmod_dmcomp_free

#endif /* DMOD_DMCOMP_ALLOC_H */
