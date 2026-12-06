/**
 * @file dmf_fs.h
 * @brief The file operations of dmf-get, on the DMOD SAL only
 *
 * dmf-get used to run `rm -rf`, `mkdir -p`, `cp`, `cp -r` and `find` through system(). These are the same operations
 * written on the file SAL (Dmod_FileOpen, Dmod_OpenDir, Dmod_MakeDir, ...), so one source builds as the host tool
 * (the SAL goes to the C library) and as a module (the SAL goes to dmvfs).
 *
 * The functions return 0 on success and -1 on failure, like the shell commands they replace.
 */
#ifndef DMF_FS_H
#define DMF_FS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** A directory (what the path names can be opened as a directory) */
bool DmfFs_IsDir( const char* path );

/** A file that is not a directory */
bool DmfFs_IsFile( const char* path );

/** Anything: a file or a directory */
bool DmfFs_Exists( const char* path );

/** Size of a file in bytes; false when the file cannot be opened or is bigger than size_t */
bool DmfFs_FileSize( const char* path, size_t* size );

/** `mkdir -p`: the directory and its missing parents; 0 also when it exists already */
int DmfFs_MakeDirs( const char* path );

/** `rm -rf`: a file or a directory with everything in it; 0 also when there is nothing to remove */
int DmfFs_RemoveTree( const char* path );

/** `rm -rf <dir>/` followed by a star: everything in the directory, the directory stays */
int DmfFs_RemoveContents( const char* dir );

/** `rm -f`: a file; 0 also when it does not exist */
int DmfFs_RemoveFile( const char* path );

/** `cp`: a file; when `destination` is a directory the file lands in it under its own name */
int DmfFs_CopyFile( const char* source, const char* destination );

/** `cp -r <source>/. <destination>`: the contents of a directory, the destination is created when missing */
int DmfFs_CopyTree( const char* source, const char* destination );

/** `cp -r <source> <destination>`: a directory; it lands in `destination` under its own name when that exists */
int DmfFs_CopyDir( const char* source, const char* destination );

/**
 * `find <dir> -type f -name "*.<removed>"` removing every file that has a sibling of the same name with the
 * extension `<kept>` (`a.dmf` next to `a.dmfc`), in the directory and below it.
 */
int DmfFs_RemoveShadowed( const char* dir, const char* removed, const char* kept );

/** `unzip -o -q <archive> -d <directory>` */
int DmfFs_Unzip( const char* archive, const char* directory );

/**
 * Directory for temporary files: DMOD_TMP_DIR, else TMPDIR, else /tmp.
 * Never has a trailing slash; the pointer stays valid until the next call.
 */
const char* DmfFs_TempDir( void );

/** A new, empty directory <prefix>-<unique> (the name is taken exclusively); the path goes to `path` */
int DmfFs_MakeUniqueDir( const char* prefix, char* path, size_t size );

/** A new, empty directory <TempDir>/<name>-<unique>; the path goes to `path` */
int DmfFs_MakeTempDir( const char* name, char* path, size_t size );

#endif /* DMF_FS_H */
