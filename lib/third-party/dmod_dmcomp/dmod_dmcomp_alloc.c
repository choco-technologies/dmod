/*
 * The memory of the encoder of dmcomp (dmcomp_deflate): the heap of DMOD, with the library as its owner.
 *
 * dmcomp defines dmcomp_malloc/dmcomp_free as weak (malloc and free); these win. The memory is freed before
 * dmcomp_deflate returns, so it does not matter which process called it.
 */
#include "dmod.h"
#include "dmcomp.h"

void* dmcomp_malloc( size_t size )
{
    return Dmod_Malloc( size );
}

void dmcomp_free( void* memory )
{
    Dmod_Free( memory );
}
