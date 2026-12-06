/**
 * @file main.c
 * @brief dmf-get: the command. Everything it does is in DmfGet_Main() (dmf_get.c): on the host linked in, on dmodOS the library
 *        module libdmfget, so that the code and the tables are in memory once, not once per run.
 */
#include "dmod.h"
#include "dmf_get.h"

int main(int argc, char* argv[])
{
    return DmfGet_Main(argc, argv);
}
