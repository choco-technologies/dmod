/**
 * @file dmf_fs.c
 * @brief The file operations of dmf-get, on the DMOD SAL only (see dmf_fs.h)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dmod.h"
#include "dmf_fs.h"
#if DMOD_MODULE_EN == ON
#include "libzip.h"
#endif

#define DMF_FS_PATH_MAX     1024    //!< The longest path handled
#define DMF_FS_NAME_MAX     256     //!< The longest name of a directory entry
#define DMF_FS_COPY_CHUNK   1024    //!< Bytes copied at a time (the stack of a module is small)
#define DMF_FS_MAX_DEPTH    12      //!< The deepest directory tree copied or removed
#define DMF_FS_TEMP_TRIES   1000    //!< Names tried for a temporary directory

static bool IsDotEntry( const char* name )
{
    return strcmp( name, "." ) == 0 || strcmp( name, ".." ) == 0;
}

/** `<dir>/<name>` into `path`; false when it does not fit */
static bool JoinPath( char* path, size_t size, const char* dir, const char* name )
{
    int length = Dmod_SnPrintf( path, size, "%s/%s", dir, name );
    return length > 0 && (size_t)length < size;
}

bool DmfFs_IsDir( const char* path )
{
    void* dir = Dmod_OpenDir( path );
    if( dir == NULL )
    {
        return false;
    }
    Dmod_CloseDir( dir );
    return true;
}

bool DmfFs_IsFile( const char* path )
{
    Dmod_FileStat_t info;
    return Dmod_FileStat( path, &info ) == 0 && !DmfFs_IsDir( path );
}

bool DmfFs_Exists( const char* path )
{
    Dmod_FileStat_t info;
    return Dmod_FileStat( path, &info ) == 0 || DmfFs_IsDir( path );
}

bool DmfFs_FileSize( const char* path, size_t* size )
{
    void* file = Dmod_FileOpen( path, "rb" );
    if( file == NULL )
    {
        return false;
    }
    bool ok = Dmod_FileSizeToSizeT( Dmod_FileSize( file ), size );
    Dmod_FileClose( file );
    return ok;
}

/* The big locals of DmfFs_MakeDirs(): on the heap, not on the stack */
typedef struct {
    char partial[DMF_FS_PATH_MAX];
} DmffsMakedirsWs_t;
static void DmffsMakedirsWs_t_Free(DmffsMakedirsWs_t** ws) { Dmod_Free(*ws); }

int DmfFs_MakeDirs( const char* path )
{
    DmffsMakedirsWs_t* ws __attribute__((cleanup(DmffsMakedirsWs_t_Free))) = Dmod_Malloc(sizeof(DmffsMakedirsWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return -1;
    }

    if( path == NULL || path[0] == '\0' || strlen( path ) >= sizeof( ws->partial ) )
    {
        return -1;
    }
    strcpy( ws->partial, path );

    for( char* p = ws->partial + 1; *p != '\0'; p++ )
    {
        if( *p == '/' )
        {
            *p = '\0';
            if( !DmfFs_IsDir( ws->partial ) && Dmod_MakeDir( ws->partial, 0755 ) != 0 && !DmfFs_IsDir( ws->partial ) )
            {
                return -1;
            }
            *p = '/';
        }
    }
    return DmfFs_IsDir( ws->partial ) || Dmod_MakeDir( ws->partial, 0755 ) == 0 || DmfFs_IsDir( ws->partial ) ? 0 : -1;
}

/* The big locals of RemoveContents(): on the heap, not on the stack */
typedef struct {
    char child[DMF_FS_PATH_MAX];
} RemovecontentsWs_t;
static void RemovecontentsWs_t_Free(RemovecontentsWs_t** ws) { Dmod_Free(*ws); }

static int RemoveContents( const char* dir_path, int depth )
{
    RemovecontentsWs_t* ws __attribute__((cleanup(RemovecontentsWs_t_Free))) = Dmod_Malloc(sizeof(RemovecontentsWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return -1;
    }
    void* dir = Dmod_OpenDir( dir_path );
    if( dir == NULL )
    {
        return -1;
    }
    if( depth >= DMF_FS_MAX_DEPTH )
    {
        Dmod_CloseDir( dir );
        return -1;
    }

    /* The names are collected first: removing an entry while the directory is read may skip its neighbours. */
    char (*names)[DMF_FS_NAME_MAX] = NULL;
    size_t count = 0;
    size_t capacity = 0;
    int result = 0;
    const char* name;

    while( ( name = Dmod_ReadDir( dir ) ) != NULL )
    {
        if( IsDotEntry( name ) )
        {
            continue;
        }
        if( strlen( name ) >= DMF_FS_NAME_MAX )
        {
            result = -1;
            continue;
        }
        if( count == capacity )
        {
            size_t new_capacity = capacity == 0 ? 8 : capacity * 2;
            void* grown = Dmod_Realloc( names, new_capacity * sizeof( *names ) );
            if( grown == NULL )
            {
                result = -1;
                break;
            }
            names = grown;
            capacity = new_capacity;
        }
        strcpy( names[count++], name );
    }
    Dmod_CloseDir( dir );

    for( size_t i = 0; i < count; i++ )
    {
        if( !JoinPath( ws->child, sizeof( ws->child ), dir_path, names[i] ) )
        {
            result = -1;
        }
        else if( DmfFs_IsDir( ws->child ) )
        {
            if( RemoveContents( ws->child, depth + 1 ) != 0 || Dmod_RemoveDir( ws->child ) != 0 )
            {
                result = -1;
            }
        }
        else if( Dmod_FileRemove( ws->child ) != 0 )
        {
            result = -1;
        }
    }
    Dmod_Free( names );
    return result;
}

int DmfFs_RemoveContents( const char* dir )
{
    return dir != NULL ? RemoveContents( dir, 0 ) : -1;
}

int DmfFs_RemoveTree( const char* path )
{
    if( path == NULL || path[0] == '\0' || strcmp( path, "/" ) == 0 )
    {
        return -1;
    }
    if( DmfFs_IsDir( path ) )
    {
        return RemoveContents( path, 0 ) == 0 && Dmod_RemoveDir( path ) == 0 ? 0 : -1;
    }
    return DmfFs_RemoveFile( path );
}

int DmfFs_RemoveFile( const char* path )
{
    if( path == NULL || !DmfFs_Exists( path ) )
    {
        return path != NULL ? 0 : -1;
    }
    return Dmod_FileRemove( path );
}

/** The part of `path` after the last slash */
static const char* BaseName( const char* path )
{
    const char* slash = strrchr( path, '/' );
    return slash != NULL ? slash + 1 : path;
}

/* The big locals of DmfFs_CopyFile(): on the heap, not on the stack */
typedef struct {
    char target[DMF_FS_PATH_MAX];
    char chunk[DMF_FS_COPY_CHUNK];
} DmffsCopyfileWs_t;
static void DmffsCopyfileWs_t_Free(DmffsCopyfileWs_t** ws) { Dmod_Free(*ws); }

int DmfFs_CopyFile( const char* source, const char* destination )
{
    DmffsCopyfileWs_t* ws __attribute__((cleanup(DmffsCopyfileWs_t_Free))) = Dmod_Malloc(sizeof(DmffsCopyfileWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return -1;
    }

    if( source == NULL || destination == NULL )
    {
        return -1;
    }
    if( DmfFs_IsDir( destination ) )
    {
        if( !JoinPath( ws->target, sizeof( ws->target ), destination, BaseName( source ) ) )
        {
            return -1;
        }
        destination = ws->target;
    }
    if( strcmp( source, destination ) == 0 )
    {
        return -1;
    }

    void* in = Dmod_FileOpen( source, "rb" );
    if( in == NULL )
    {
        return -1;
    }
    void* out = Dmod_FileOpen( destination, "wb" );
    if( out == NULL )
    {
        Dmod_FileClose( in );
        return -1;
    }

    int result = 0;
    size_t read;
    while( ( read = Dmod_FileRead( ws->chunk, 1, sizeof( ws->chunk ), in ) ) > 0 )
    {
        if( Dmod_FileWrite( ws->chunk, 1, read, out ) != read )
        {
            result = -1;
            break;
        }
    }
    Dmod_FileClose( in );
    Dmod_FileClose( out );
    if( result != 0 )
    {
        Dmod_FileRemove( destination );
    }
    return result;
}

/* The big locals of CopyTree(): on the heap, not on the stack */
typedef struct {
    char from[DMF_FS_PATH_MAX];
    char to[DMF_FS_PATH_MAX];
} CopytreeWs_t;
static void CopytreeWs_t_Free(CopytreeWs_t** ws) { Dmod_Free(*ws); }

static int CopyTree( const char* source, const char* destination, int depth )
{
    CopytreeWs_t* ws __attribute__((cleanup(CopytreeWs_t_Free))) = Dmod_Malloc(sizeof(CopytreeWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return -1;
    }
    if( depth >= DMF_FS_MAX_DEPTH || DmfFs_MakeDirs( destination ) != 0 )
    {
        return -1;
    }
    void* dir = Dmod_OpenDir( source );
    if( dir == NULL )
    {
        return -1;
    }

    int result = 0;
    const char* name;
    while( result == 0 && ( name = Dmod_ReadDir( dir ) ) != NULL )
    {
        if( IsDotEntry( name ) )
        {
            continue;
        }
        if( !JoinPath( ws->from, sizeof( ws->from ), source, name ) || !JoinPath( ws->to, sizeof( ws->to ), destination, name ) )
        {
            result = -1;
        }
        else if( DmfFs_IsDir( ws->from ) )
        {
            /* Nested: the directory handle stays open, so the depth bounds the handles held at once. */
            result = CopyTree( ws->from, ws->to, depth + 1 );
        }
        else
        {
            result = DmfFs_CopyFile( ws->from, ws->to );
        }
    }
    Dmod_CloseDir( dir );
    return result;
}

int DmfFs_CopyTree( const char* source, const char* destination )
{
    return source != NULL && destination != NULL ? CopyTree( source, destination, 0 ) : -1;
}

/* The big locals of DmfFs_CopyDir(): on the heap, not on the stack */
typedef struct {
    char target[DMF_FS_PATH_MAX];
} DmffsCopydirWs_t;
static void DmffsCopydirWs_t_Free(DmffsCopydirWs_t** ws) { Dmod_Free(*ws); }

int DmfFs_CopyDir( const char* source, const char* destination )
{
    DmffsCopydirWs_t* ws __attribute__((cleanup(DmffsCopydirWs_t_Free))) = Dmod_Malloc(sizeof(DmffsCopydirWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return -1;
    }

    if( source == NULL || destination == NULL )
    {
        return -1;
    }
    if( DmfFs_IsDir( destination ) )
    {
        if( !JoinPath( ws->target, sizeof( ws->target ), destination, BaseName( source ) ) )
        {
            return -1;
        }
        destination = ws->target;
    }
    return CopyTree( source, destination, 0 );
}

/** True when `name` ends with `.extension` */
static bool HasExtension( const char* name, const char* extension )
{
    size_t name_length = strlen( name );
    size_t extension_length = strlen( extension );
    return name_length > extension_length + 1 &&
           name[name_length - extension_length - 1] == '.' &&
           strcmp( name + name_length - extension_length, extension ) == 0;
}

/* The big locals of RemoveShadowed(): on the heap, not on the stack */
typedef struct {
    char path[DMF_FS_PATH_MAX];
    char sibling[DMF_FS_PATH_MAX];
} RemoveshadowedWs_t;
static void RemoveshadowedWs_t_Free(RemoveshadowedWs_t** ws) { Dmod_Free(*ws); }

static int RemoveShadowed( const char* dir_path, const char* removed, const char* kept, int depth )
{
    RemoveshadowedWs_t* ws __attribute__((cleanup(RemoveshadowedWs_t_Free))) = Dmod_Malloc(sizeof(RemoveshadowedWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return -1;
    }
    void* dir = Dmod_OpenDir( dir_path );
    const char* name;
    int result = 0;

    if( dir == NULL || depth >= DMF_FS_MAX_DEPTH )
    {
        if( dir != NULL )
        {
            Dmod_CloseDir( dir );
        }
        return -1;
    }
    while( ( name = Dmod_ReadDir( dir ) ) != NULL )
    {
        if( IsDotEntry( name ) )
        {
            continue;
        }
        if( !JoinPath( ws->path, sizeof( ws->path ), dir_path, name ) )
        {
            result = -1;
        }
        else if( DmfFs_IsDir( ws->path ) )
        {
            if( RemoveShadowed( ws->path, removed, kept, depth + 1 ) != 0 )
            {
                result = -1;
            }
        }
        else if( HasExtension( name, removed ) )
        {
            /* <ws->path without the extension>.<kept>; room for the longer extension is kept in the buffer */
            size_t stem = strlen( ws->path ) - strlen( removed );
            if( stem + strlen( kept ) < sizeof( ws->path ) )
            {
                memcpy( ws->sibling, ws->path, stem );
                strcpy( ws->sibling + stem, kept );
                if( DmfFs_IsFile( ws->sibling ) && Dmod_FileRemove( ws->path ) != 0 )
                {
                    result = -1;
                }
            }
        }
    }
    Dmod_CloseDir( dir );
    return result;
}

int DmfFs_RemoveShadowed( const char* dir, const char* removed, const char* kept )
{
    return dir != NULL && removed != NULL && kept != NULL ? RemoveShadowed( dir, removed, kept, 0 ) : -1;
}

#if DMOD_MODULE_EN == ON
/* A module extracts with libzip (a library module of its own: it is not in the binary of the loader, and there is no shell to call unzip) */
int DmfFs_Unzip( const char* archive, const char* directory )
{
    int result = LIBZIP_OK;
    libzip_reader_t reader = libzip_open( archive, &result );

    if( reader == NULL )
    {
        DMOD_LOG_ERROR( "Cannot open %s: %s\n", archive, libzip_strerror( result ) );
        return -1;
    }
    result = libzip_extract_all( reader, directory, NULL, NULL );
    libzip_close( reader );
    if( result != LIBZIP_OK )
    {
        DMOD_LOG_ERROR( "Cannot extract %s: %s\n", archive, libzip_strerror( result ) );
        return -1;
    }
    return 0;
}
#else
/* The tool of the host is not a module of dmodOS: it has no libzip, the system has unzip */
/* The big locals of DmfFs_Unzip(): on the heap, not on the stack */
typedef struct {
    char command[2 * DMF_FS_PATH_MAX + 32];
} DmffsUnzipWs_t;
static void DmffsUnzipWs_t_Free(DmffsUnzipWs_t** ws) { Dmod_Free(*ws); }

int DmfFs_Unzip( const char* archive, const char* directory )
{
    DmffsUnzipWs_t* ws __attribute__((cleanup(DmffsUnzipWs_t_Free))) = Dmod_Malloc(sizeof(DmffsUnzipWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return -1;
    }
    int length = Dmod_SnPrintf( ws->command, sizeof( ws->command ), "unzip -o -q \"%s\" -d \"%s\"", archive, directory );
    if( length <= 0 || (size_t)length >= sizeof( ws->command ) )
    {
        return -1;
    }
    return system( ws->command ) == 0 ? 0 : -1;
}
#endif

const char* DmfFs_TempDir( void )
{
    static char temp[DMF_FS_PATH_MAX];
    const char* value = Dmod_GetEnv( "DMOD_TMP_DIR" );

    if( value == NULL || value[0] == '\0' )
    {
        value = Dmod_GetEnv( "TMPDIR" );
    }
    if( value == NULL || value[0] == '\0' || strlen( value ) >= sizeof( temp ) )
    {
        value = "/tmp";
    }
    strcpy( temp, value );

    size_t length = strlen( temp );
    while( length > 1 && temp[length - 1] == '/' )
    {
        temp[--length] = '\0';
    }
    return temp;
}

int DmfFs_MakeUniqueDir( const char* prefix, char* path, size_t size )
{
    /* The directory is made exclusively: Dmod_MakeDir fails when the name is taken, so two runs never share one. */
    for( int attempt = 0; attempt < DMF_FS_TEMP_TRIES; attempt++ )
    {
        int length = Dmod_SnPrintf( path, size, "%s-%d", prefix, attempt );
        if( length <= 0 || (size_t)length >= size )
        {
            return -1;
        }
        if( !DmfFs_Exists( path ) && Dmod_MakeDir( path, 0700 ) == 0 )
        {
            return 0;
        }
    }
    return -1;
}

/* The big locals of DmfFs_MakeTempDir(): on the heap, not on the stack */
typedef struct {
    char prefix[DMF_FS_PATH_MAX];
} DmffsMaketempdirWs_t;
static void DmffsMaketempdirWs_t_Free(DmffsMaketempdirWs_t** ws) { Dmod_Free(*ws); }

int DmfFs_MakeTempDir( const char* name, char* path, size_t size )
{
    DmffsMaketempdirWs_t* ws __attribute__((cleanup(DmffsMaketempdirWs_t_Free))) = Dmod_Malloc(sizeof(DmffsMaketempdirWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return -1;
    }
    const char* base = DmfFs_TempDir();
    int length = Dmod_SnPrintf( ws->prefix, sizeof( ws->prefix ), "%s/%s-%d", base, name, (int)Dmod_GetCurrentPid() );

    if( length <= 0 || (size_t)length >= sizeof( ws->prefix ) || DmfFs_MakeDirs( base ) != 0 )
    {
        return -1;
    }
    return DmfFs_MakeUniqueDir( ws->prefix, path, size );
}
