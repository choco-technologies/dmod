/**
 * @file dmf_get.h
 * @brief The interface between the command dmf-get (main.c) and its implementation
 *
 * On the host the implementation is linked into the tool. On dmodOS it is the library module libdmfget (loaded once, shared by every call
 * of the command), and DmfGet_Main() is its function.
 */
#ifndef DMF_GET_H
#define DMF_GET_H

#include "dmod.h"

#if DMOD_MODULE_EN == ON
#include "libdmfget_defs.h"

/**
 * @brief Runs the dmf-get command (everything main() of the tool does)
 *
 * The state of a run does not outlive it: the library stays loaded between the calls, so every call starts from scratch.
 *
 * @param argc  The number of the arguments, argv[0] included
 * @param argv  The arguments of the command line
 * @return The exit code of the command: 0 on success
 */
dmod_libdmfget_api(1.0, int, _main, (int argc, char* argv[]));

#define DmfGet_Main     libdmfget_main
#else
int DmfGet_Main(int argc, char* argv[]);
#endif

#endif /* DMF_GET_H */
