/*
 * The deflate encoder of dmcomp, compiled into the module that uses it (it is an INTERFACE source of dmod_dmcomp).
 *
 * The encoder allocates its work memory (~330 kB). In a module that is Dmod_Malloc(): the memory is attributed to
 * DMOD_CURRENT_ALLOCATOR of the module it is compiled into - the library itself, or the running process for an application -
 * so it must be compiled once per module, not once for all of them in a static library.
 */
#include "dmod.h"

#define DMCOMP_MALLOC   Dmod_Malloc
#define DMCOMP_FREE     Dmod_Free

#include "../dmcomp/src/dmcomp_deflate.c"
