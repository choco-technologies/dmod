/**
 * @file dmf_get.c
 * @brief DMF Package Manager - the implementation of the dmf-get tool
 *
 * Downloads and manages DMF packages from manifest files. All of the logic of the command is in DmfGet_Main(): the host tool
 * (DMOD_MODE=DMOD_SYSTEM) is this file and main.c linked together; on dmodOS (DMOD_MODE=DMOD_MODULE) this file is the library module
 * libdmfget, which stays in memory, and dmf-get (main.c) is only the command that calls it.
 */

#define _POSIX_C_SOURCE 200809L

/* The library module registers the API it exports (DmfGet_Main) in this file */
#if defined( DMOD_MODULE ) && ( DMOD_MODULE == 1 )
#define DMOD_ENABLE_REGISTRATION ON
#endif

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <inttypes.h>
#include "dmod.h"
#if DMOD_MODULE_EN == ON
#include "dmcurl_compat.h"      /* the module: libcurl's names on top of dmcurl */
#else
#include <curl/curl.h>
#endif
#include "dmod_manifest.h"
#include "dmod_dependencies.h"
#include "dmod_version.h"
#include "dmod_resource.h"
#include "dmf_fs.h"
#include "dmf_get.h"
#include "../../lib/dmod_screen.h"

// Default paths
#define DEFAULT_DMF_DIR "./dmf"
#define DEFAULT_DMFC_DIR "./dmfc"
#define DEFAULT_MANIFEST "manifest.dmm"
#define DEFAULT_MANIFEST_URL "https://raw.githubusercontent.com/choco-technologies/dmod-registry/refs/heads/main/manifest.dmm"

// Environment variables
#define ENV_TOOLS_NAME "DMOD_TOOLS_NAME"
#define ENV_DMF_DIR "DMOD_DMF_DIR"
#define ENV_DMFC_DIR "DMOD_DMFC_DIR"
#define ENV_MANIFEST "DMOD_MANIFEST"
#define ENV_INC_DIR "DMOD_INC_DIR"
#define ENV_DOC_DIR "DMOD_DOC_DIR"
#define ENV_LIB_DIR "DMOD_LIB_DIR"
#define ENV_VIEWS_DIR "DMOD_VIEWS_DIR"
#define ENV_ICONS_DIR "DMOD_ICONS_DIR"
#define ENV_LICENSE_DIR "DMOD_LICENSE_DIR"
#define ENV_PACKAGE_DIR "DMOD_PACKAGE_DIR"
#define ENV_BUILTIN_DIR "DMOD_BUILTIN_DIR"
#define ENV_CACHE_DIR "DMOD_CACHE_DIR"
#define ENV_AUTH_HEADER "DMOD_AUTH_HEADER"

// Cache directories
#define CACHE_MANIFESTS_SUBDIR "manifests"
#define CACHE_PACKAGES_SUBDIR "packages"

// Buffer sizes
#define DMOD_MAX_PATH_LEN 1024
#define DMOD_MAX_CMD_LEN 2048

// Maximum number of user-defined variables
#define MAX_USER_VARIABLES 32

// Structure to hold user-defined variables
typedef struct {
    char name[128];
    char value[512];
} UserVariable_t;

// Array of user-defined variables (on the heap: allocated with the first one, freed at the end of the run)
static UserVariable_t* g_user_variables = NULL;
static size_t g_user_variable_count = 0;

/**
 * @brief Add a user-defined variable
 * 
 * @param name Variable name
 * @param value Variable value
 * @return true if added successfully, false if array is full
 */
static bool AddUserVariable(const char* name, const char* value) {
    if (g_user_variable_count >= MAX_USER_VARIABLES) {
        return false;
    }
    if (g_user_variables == NULL) {
        g_user_variables = (UserVariable_t*)Dmod_Malloc(MAX_USER_VARIABLES * sizeof(UserVariable_t));
        if (g_user_variables == NULL) {
            return false;
        }
    }
    
    strncpy(g_user_variables[g_user_variable_count].name, name, sizeof(g_user_variables[0].name) - 1);
    g_user_variables[g_user_variable_count].name[sizeof(g_user_variables[0].name) - 1] = '\0';
    
    strncpy(g_user_variables[g_user_variable_count].value, value, sizeof(g_user_variables[0].value) - 1);
    g_user_variables[g_user_variable_count].value[sizeof(g_user_variables[0].value) - 1] = '\0';
    
    g_user_variable_count++;
    return true;
}

/**
 * @brief Get value of a user-defined variable
 * 
 * @param name Variable name
 * @return Variable value or NULL if not found
 */
static const char* GetUserVariable(const char* name) {
    for (size_t i = 0; i < g_user_variable_count; i++) {
        if (strcmp(g_user_variables[i].name, name) == 0) {
            return g_user_variables[i].value;
        }
    }
    return NULL;
}

// Maximum number of --config-map entries
#define MAX_CONFIG_MAP_ENTRIES 32

// Structure to hold a single --config-map "<tag>:<dir>" entry
typedef struct {
    char tag[128];
    char dir[DMOD_MAX_PATH_LEN];
} ConfigMapEntry_t;

// Array of --config-map entries (on the heap: allocated with the first one, freed at the end of the run)
static ConfigMapEntry_t* g_config_map_entries = NULL;
static size_t g_config_map_count = 0;

/**
 * @brief Add a --config-map entry
 *
 * @param tag Configuration tag
 * @param dir Destination directory for configs with this tag
 * @return true if added successfully, false if array is full
 */
static bool AddConfigMapEntry(const char* tag, const char* dir) {
    if (g_config_map_count >= MAX_CONFIG_MAP_ENTRIES) {
        return false;
    }
    if (g_config_map_entries == NULL) {
        g_config_map_entries = (ConfigMapEntry_t*)Dmod_Malloc(MAX_CONFIG_MAP_ENTRIES * sizeof(ConfigMapEntry_t));
        if (g_config_map_entries == NULL) {
            return false;
        }
    }

    strncpy(g_config_map_entries[g_config_map_count].tag, tag, sizeof(g_config_map_entries[0].tag) - 1);
    g_config_map_entries[g_config_map_count].tag[sizeof(g_config_map_entries[0].tag) - 1] = '\0';

    strncpy(g_config_map_entries[g_config_map_count].dir, dir, sizeof(g_config_map_entries[0].dir) - 1);
    g_config_map_entries[g_config_map_count].dir[sizeof(g_config_map_entries[0].dir) - 1] = '\0';

    g_config_map_count++;
    return true;
}

/**
 * @brief Get the destination directory mapped to a configuration tag
 *
 * @param tag Configuration tag
 * @return Destination directory, or NULL if the tag has no mapping
 */
static const char* GetConfigMapDir(const char* tag) {
    for (size_t i = 0; i < g_config_map_count; i++) {
        if (strcmp(g_config_map_entries[i].tag, tag) == 0) {
            return g_config_map_entries[i].dir;
        }
    }
    return NULL;
}

/* The big locals of ParseConfigMap(): on the heap, not on the stack */
typedef struct {
    char buffer[DMOD_MAX_CMD_LEN];
} ParseconfigmapWs_t;
static void ParseconfigmapWs_t_Free(ParseconfigmapWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Parse a --config-map option value
 *
 * Expected format: "<tag>:<dir>;<tag2>:<dir2>;..."
 *
 * @param spec The --config-map option value
 * @return true if parsed successfully, false on malformed input
 */
static bool ParseConfigMap(const char* spec) {
    ParseconfigmapWs_t* ws __attribute__((cleanup(ParseconfigmapWs_t_Free))) = Dmod_Malloc(sizeof(ParseconfigmapWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    if (strlen(spec) >= DMOD_MAX_CMD_LEN) {
        DMOD_LOG_ERROR("--config-map value too long\n");
        return false;
    }

    strncpy(ws->buffer, spec, sizeof(ws->buffer) - 1);
    ws->buffer[sizeof(ws->buffer) - 1] = '\0';

    char* saveptr = NULL;
    char* pair = strtok_r(ws->buffer, ";", &saveptr);

    while (pair) {
        // Trim leading whitespace
        while (*pair == ' ' || *pair == '\t') pair++;

        char* colon = strchr(pair, ':');
        if (!colon) {
            DMOD_LOG_ERROR("Invalid --config-map entry (expected <tag>:<dir>): %s\n", pair);
            return false;
        }

        *colon = '\0';
        const char* tag = pair;
        char* dir = colon + 1;

        // Trim trailing whitespace from tag
        char* tag_end = colon - 1;
        while (tag_end >= tag && (*tag_end == ' ' || *tag_end == '\t')) {
            *tag_end = '\0';
            tag_end--;
        }

        // Trim leading/trailing whitespace from dir
        while (*dir == ' ' || *dir == '\t') dir++;
        char* dir_end = dir + strlen(dir) - 1;
        while (dir_end >= dir && (*dir_end == ' ' || *dir_end == '\t')) {
            *dir_end = '\0';
            dir_end--;
        }

        if (tag[0] == '\0' || dir[0] == '\0') {
            DMOD_LOG_ERROR("Invalid --config-map entry (empty tag or directory)\n");
            return false;
        }

        if (!AddConfigMapEntry(tag, dir)) {
            DMOD_LOG_ERROR("Too many --config-map entries (max %d)\n", MAX_CONFIG_MAP_ENTRIES);
            return false;
        }

        pair = strtok_r(NULL, ";", &saveptr);
    }

    return true;
}

/**
 * @brief Resolve the destination directory for copying a module's configuration file
 *
 * If the configuration entry has a tag and that tag is present in the
 * --config-map, the mapped directory is used. Otherwise falls back to
 * the directory given via --config-dir (which may be NULL).
 *
 * @param tag Configuration tag (may be NULL or empty if not tagged)
 * @param default_config_dir Directory from --config-dir (may be NULL)
 * @return Destination directory to use, or NULL if configuration should not be copied
 */
static const char* ResolveConfigDestDir(const char* tag, const char* default_config_dir) {
    if (tag && tag[0] != '\0') {
        const char* mapped_dir = GetConfigMapDir(tag);
        if (mapped_dir) {
            return mapped_dir;
        }
        DMOD_LOG_WARN("No --config-map entry for tag '%s'%s\n", tag,
                      default_config_dir ? ", falling back to --config-dir" : "");
    }
    return default_config_dir;
}

/**
 * @brief Substitute variables in a string
 * 
 * Replaces ${VAR_NAME} with variable values.
 * Checks user-defined variables first, then environment variables.
 * 
 * @param input Input string with variables
 * @param output Output buffer
 * @param output_size Size of output buffer
 * @return true on success, false on buffer overflow
 */
static bool SubstituteConfigVariables(const char* input, char* output, size_t output_size) {
    const char* src = input;
    char* dst = output;
    char* dst_end = output + output_size - 1;
    
    while (*src && dst < dst_end) {
        if (src[0] == '$' && src[1] == '{') {
            // Found variable start
            const char* var_start = src + 2;
            const char* var_end = strchr(var_start, '}');
            
            if (!var_end) {
                // Malformed variable, copy as-is
                *dst++ = *src++;
                continue;
            }
            
            // Extract variable name
            size_t var_len = var_end - var_start;
            char var_name[128];
            if (var_len >= sizeof(var_name)) {
                // Variable name too long, copy as-is
                *dst++ = *src++;
                continue;
            }
            
            strncpy(var_name, var_start, var_len);
            var_name[var_len] = '\0';
            
            // Substitute variable (check user variables first, then environment)
            const char* value = GetUserVariable(var_name);
            if (!value) {
                value = Dmod_GetEnv(var_name);
            }
            
            if (value) {
                size_t value_len = strlen(value);
                if (dst + value_len >= dst_end) {
                    // Buffer overflow
                    return false;
                }
                strcpy(dst, value);
                dst += value_len;
            } else {
                // Variable not found, keep the original ${var} syntax
                size_t placeholder_len = (var_end - src) + 1;
                if (dst + placeholder_len >= dst_end) {
                    return false;
                }
                strncpy(dst, src, placeholder_len);
                dst += placeholder_len;
            }
            
            src = var_end + 1;
        } else {
            *dst++ = *src++;
        }
    }
    
    if (dst >= dst_end && *src) {
        // Buffer overflow
        return false;
    }
    
    *dst = '\0';
    return true;
}

// Global cache directory
static char* g_cache_dir = NULL;   // on the heap (DMOD_MAX_PATH_LEN), allocated by InitCacheDir
static bool g_cache_enabled = true;

/**
 * @brief Structure to hold download data for curl
 */
typedef struct {
    char* data;
    size_t size;
} DownloadBuffer_t;

/**
 * @brief Create directory recursively (mkdir -p equivalent)
 * 
 * @param path Directory path to create
 * @return true if directory exists or was created, false otherwise
 */
static bool CreateDirectoryRecursive(const char* path) {
    return path != NULL && DmfFs_MakeDirs(path) == 0;
}

/* The big locals of InitCacheDir(): on the heap, not on the stack */
typedef struct {
    char manifest_dir[1024];
    char package_dir[1024];
} InitcachedirWs_t;
static void InitcachedirWs_t_Free(InitcachedirWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Initialize cache directory
 * 
 * Creates the cache directory structure if it doesn't exist.
 * Uses DMOD_CACHE_DIR environment variable or defaults to ~/.cache/dmod/dmf-get
 * 
 * @return true if cache directory is available, false otherwise
 */
static bool InitCacheDir(void) {
    InitcachedirWs_t* ws __attribute__((cleanup(InitcachedirWs_t_Free))) = Dmod_Malloc(sizeof(InitcachedirWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    if (g_cache_dir != NULL && g_cache_dir[0] != '\0') {
        return true;  // Already initialized
    }
    if (g_cache_dir == NULL) {
        g_cache_dir = (char*)Dmod_Malloc(DMOD_MAX_PATH_LEN);
        if (g_cache_dir == NULL) {
            g_cache_enabled = false;
            return false;
        }
        g_cache_dir[0] = '\0';
    }
    
    const char* cache_dir = Dmod_GetEnv(ENV_CACHE_DIR);
    if (cache_dir) {
        strncpy(g_cache_dir, cache_dir, DMOD_MAX_PATH_LEN - 1);
        g_cache_dir[DMOD_MAX_PATH_LEN - 1] = '\0';
    } else {
        // Use default: ~/.cache/dmod/dmf-get
        const char* home = Dmod_GetEnv("HOME");
        if (!home) {
            DMOD_LOG_VERBOSE("HOME environment variable not set, caching disabled\n");
            g_cache_enabled = false;
            return false;
        }
        Dmod_SnPrintf(g_cache_dir, DMOD_MAX_PATH_LEN, "%s/.cache/dmod/dmf-get", home);
    }
    
    // Create cache directory structure
    
    Dmod_SnPrintf(ws->manifest_dir, sizeof(ws->manifest_dir), "%s/%s", g_cache_dir, CACHE_MANIFESTS_SUBDIR);
    Dmod_SnPrintf(ws->package_dir, sizeof(ws->package_dir), "%s/%s", g_cache_dir, CACHE_PACKAGES_SUBDIR);
    
    // Create directories using safe function
    if (!CreateDirectoryRecursive(ws->manifest_dir) || !CreateDirectoryRecursive(ws->package_dir)) {
        DMOD_LOG_VERBOSE("Failed to create cache directories, caching disabled\n");
        g_cache_enabled = false;
        return false;
    }
    
    DMOD_LOG_VERBOSE("Cache directory: %s\n", g_cache_dir);
    return true;
}

/**
 * @brief Generate a cache filename from a URL
 * 
 * Creates a safe filename based on the URL by hashing it.
 * Uses a simple hash to avoid issues with special characters in URLs.
 * 
 * @param url URL to generate cache filename for
 * @param filename Output buffer for filename
 * @param filename_size Size of output buffer
 */
static void GenerateCacheFilename(const char* url, char* filename, size_t filename_size) {
    // Simple hash function (djb2) using fixed-width integer for portability
    uint64_t hash = 5381;
    const char* str = url;
    int c;
    
    while ((c = *str++)) {
        hash = ((hash << 5) + hash) + c; /* hash * 33 + c */
    }
    
    // Use hash plus some URL context for filename
    // Extract last part of URL for readability
    const char* last_slash = strrchr(url, '/');
    const char* url_part = last_slash ? last_slash + 1 : url;
    
    // Sanitize URL part (keep only alphanumeric, dash, underscore, dot)
    char safe_url_part[128] = {0};
    size_t j = 0;
    for (size_t i = 0; url_part[i] && j < sizeof(safe_url_part) - 1; i++) {
        char c = url_part[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || 
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            safe_url_part[j++] = c;
        }
    }
    safe_url_part[j] = '\0';
    
    if (safe_url_part[0] == '\0') {
        Dmod_SnPrintf(filename, filename_size, "%016" PRIx64, hash);
    } else {
        Dmod_SnPrintf(filename, filename_size, "%016" PRIx64 "-%s", hash, safe_url_part);
    }
}

/**
 * @brief Get path to cached file
 * 
 * @param url URL being cached
 * @param is_manifest true if this is a manifest file, false for package
 * @param cache_path Output buffer for cache path
 * @param cache_path_size Size of output buffer
 * @return true if cache path was generated, false otherwise
 */
static bool GetCachePath(const char* url, bool is_manifest, char* cache_path, size_t cache_path_size) {
    if (!g_cache_enabled || !InitCacheDir()) {
        return false;
    }
    
    char filename[256];
    GenerateCacheFilename(url, filename, sizeof(filename));
    
    const char* subdir = is_manifest ? CACHE_MANIFESTS_SUBDIR : CACHE_PACKAGES_SUBDIR;
    Dmod_SnPrintf(cache_path, cache_path_size, "%s/%s/%s", g_cache_dir, subdir, filename);
    
    return true;
}

/**
 * @brief Check if file exists in cache
 * 
 * @param cache_path Path to cached file
 * @return true if file exists in cache, false otherwise
 */
static bool IsCached(const char* cache_path) {
    return DmfFs_Exists(cache_path);
}

/**
 * @brief Load data from cache
 * 
 * @param cache_path Path to cached file
 * @param buffer Output buffer pointer (will be allocated)
 * @param size Output size of data
 * @return true if data was loaded successfully, false otherwise
 */
static bool LoadFromCache(const char* cache_path, char** buffer, size_t* size) {
    void* file = Dmod_FileOpen(cache_path, "rb");
    if (!file) {
        return false;
    }
    
    // The size comes from the SAL (the file is not a C library FILE in a module)
    size_t file_size;
    if (!Dmod_FileSizeToSizeT(Dmod_FileSize(file), &file_size)) {
        Dmod_FileClose(file);
        return false;
    }
    
    // Allocate buffer
    char* data = (char*)Dmod_Malloc(file_size + 1);
    if (!data) {
        Dmod_FileClose(file);
        return false;
    }
    
    // Read data
    size_t read_size = Dmod_FileRead(data, 1, file_size, file);
    Dmod_FileClose(file);
    
    if (read_size != (size_t)file_size) {
        Dmod_Free(data);
        return false;
    }
    
    data[file_size] = '\0';
    *buffer = data;
    *size = file_size;
    
    DMOD_LOG_VERBOSE("Loaded from cache: %s (%zu bytes)\n", cache_path, *size);
    return true;
}

/**
 * @brief Save data to cache
 * 
 * @param cache_path Path to cache file
 * @param buffer Data to save
 * @param size Size of data
 * @return true if data was saved successfully, false otherwise
 */
static bool SaveToCache(const char* cache_path, const char* buffer, size_t size) {
    void* file = Dmod_FileOpen(cache_path, "wb");
    if (!file) {
        DMOD_LOG_VERBOSE("Failed to create cache file: %s\n", cache_path);
        return false;
    }
    
    size_t written = Dmod_FileWrite(buffer, 1, size, file);
    Dmod_FileClose(file);
    
    if (written != size) {
        DMOD_LOG_VERBOSE("Failed to write complete cache file: %s\n", cache_path);
        return false;
    }
    
    DMOD_LOG_VERBOSE("Saved to cache: %s (%zu bytes)\n", cache_path, size);
    return true;
}

/**
 * @brief Remove all files from a directory
 * 
 * @param dir_path Directory path
 * @return true if successful, false otherwise
 */
static bool RemoveDirectoryContents(const char* dir_path) {
    return DmfFs_RemoveContents(dir_path) == 0;
}

/* The big locals of ClearCache(): on the heap, not on the stack */
typedef struct {
    char manifest_dir[1024];
    char package_dir[1024];
} ClearcacheWs_t;
static void ClearcacheWs_t_Free(ClearcacheWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Clear all cached data
 * 
 * Removes all files from the cache directory.
 * 
 * @return true if cache was cleared successfully, false otherwise
 */
static bool ClearCache(void) {
    ClearcacheWs_t* ws __attribute__((cleanup(ClearcacheWs_t_Free))) = Dmod_Malloc(sizeof(ClearcacheWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    if (!InitCacheDir()) {
        DMOD_LOG_ERROR("Cache directory not available\n");
        return false;
    }
    
    DMOD_LOG_INFO("Clearing cache: %s\n", g_cache_dir);
    
    // Remove contents of manifests and packages directories
    
    Dmod_SnPrintf(ws->manifest_dir, sizeof(ws->manifest_dir), "%s/%s", g_cache_dir, CACHE_MANIFESTS_SUBDIR);
    Dmod_SnPrintf(ws->package_dir, sizeof(ws->package_dir), "%s/%s", g_cache_dir, CACHE_PACKAGES_SUBDIR);
    
    bool success = true;
    if (!RemoveDirectoryContents(ws->manifest_dir)) {
        DMOD_LOG_VERBOSE("Failed to clear manifests cache\n");
        success = false;
    }
    
    if (!RemoveDirectoryContents(ws->package_dir)) {
        DMOD_LOG_VERBOSE("Failed to clear packages cache\n");
        success = false;
    }
    
    if (!success) {
        DMOD_LOG_ERROR("Failed to clear cache completely\n");
        return false;
    }
    
    DMOD_LOG_INFO("Cache cleared successfully\n");
    return true;
}

/**
 * @brief Curl write callback
 */
static size_t CurlWriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t realsize = size * nmemb;
    DownloadBuffer_t* buffer = (DownloadBuffer_t*)userp;
    
    char* new_data = Dmod_Realloc(buffer->data, buffer->size + realsize + 1);
    if (!new_data) {
        DMOD_LOG_ERROR("Out of memory\n");
        return 0;
    }
    
    buffer->data = new_data;
    memcpy(&(buffer->data[buffer->size]), contents, realsize);
    buffer->size += realsize;
    buffer->data[buffer->size] = 0;
    
    return realsize;
}

/**
 * @brief Check if a string is a local file path (not a URL)
 *
 * @param url String to check
 * @return true if it is a local file path, false otherwise
 */
static bool IsLocalPath(const char* url) {
    return url != NULL && url[0] == '/';
}

/**
 * @brief Read a local file into a newly allocated buffer
 *
 * @param path Local file path to read
 * @param buffer Output buffer pointer (caller must free with Dmod_Free)
 * @param size Output size of data
 * @return true on success, false on failure
 */
static bool ReadLocalFile(const char* path, char** buffer, size_t* size) {
    void* file = Dmod_FileOpen(path, "rb");
    if (!file) {
        DMOD_LOG_ERROR("Cannot open local file: %s\n", path);
        return false;
    }

    size_t file_size;
    if (!Dmod_FileSizeToSizeT(Dmod_FileSize(file), &file_size)) {
        DMOD_LOG_ERROR("File size invalid or too large: %s\n", path);
        Dmod_FileClose(file);
        return false;
    }

    char* data = (char*)Dmod_Malloc((size_t)file_size + 1);
    if (!data) {
        Dmod_FileClose(file);
        return false;
    }

    size_t read_size = Dmod_FileRead(data, 1, (size_t)file_size, file);
    Dmod_FileClose(file);

    if (read_size != (size_t)file_size) {
        DMOD_LOG_ERROR("Failed to read local file: %s\n", path);
        Dmod_Free(data);
        return false;
    }

    data[file_size] = '\0';
    *buffer = data;
    *size = (size_t)file_size;
    return true;
}

/* ---- HTTP authentication header for private registries ------------------
 * "<url-prefix> <Name: value>", e.g. "https://git.example.com Authorization: token abc".
 * The header is sent only with requests whose URL starts with the prefix, so a
 * token for the mirror does not leak to other hosts (e.g. the public GitHub). */
static const char* g_auth_spec = NULL;      /* the whole spec (argv or the environment) */
static size_t g_auth_prefix_len = 0;        /* length of the url-prefix in g_auth_spec */

/* libcurl: CURLOPT_HTTPHEADER is an enum value; dmcurl defines it as a macro when it can send headers */
#if DMOD_MODULE_EN != ON || defined(CURLOPT_HTTPHEADER)
#define DMF_GET_CAN_SEND_HEADERS 1
typedef struct curl_slist AuthList_t;
#else
typedef void AuthList_t;
#endif

static bool SetAuthHeader(const char* spec) {
    const char* space = strchr(spec, ' ');
    if (!space || space == spec ||
        (strncmp(spec, "http://", 7) != 0 && strncmp(spec, "https://", 8) != 0)) {
        DMOD_LOG_ERROR("Error: the authentication header must be '<http(s) url prefix> <Name: value>'\n");
        return false;
    }
    const char* header = space + 1;
    while (*header == ' ') header++;
    const char* colon = strchr(header, ':');
    if (!colon || colon == header || strpbrk(header, "\r\n") != NULL) {
        DMOD_LOG_ERROR("Error: the authentication header must look like 'Name: value'\n");
        return false;
    }
    g_auth_spec = spec;
    g_auth_prefix_len = (size_t)(space - spec);
    return true;
}

/* The header for the URL or NULL when the URL is not covered by the prefix */
static const char* AuthHeaderFor(const char* url) {
    if (!g_auth_spec || strncmp(url, g_auth_spec, g_auth_prefix_len) != 0) {
        return NULL;
    }
    char next = url[g_auth_prefix_len];
    if (next != '\0' && next != '/' && g_auth_spec[g_auth_prefix_len - 1] != '/') {
        return NULL;    /* "https://host" must not cover "https://host.evil.com" */
    }
    const char* header = g_auth_spec + g_auth_prefix_len;
    while (*header == ' ') header++;
    return header;
}

/* Adds the header to the request when the URL is covered; false if it cannot be sent */
static bool ApplyAuthHeader(CURL* curl, const char* url, AuthList_t** list) {
    *list = NULL;
    const char* header = AuthHeaderFor(url);
    if (!header) {
        return true;
    }
#ifdef DMF_GET_CAN_SEND_HEADERS
    *list = curl_slist_append(NULL, header);
    if (!*list) {
        return false;
    }
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, *list);
    return true;
#else
    (void)curl;
    DMOD_LOG_ERROR("This build of dmcurl cannot send request headers (--auth-header): %s\n", url);
    return false;
#endif
}

static void FreeAuthHeader(AuthList_t* list) {
#ifdef DMF_GET_CAN_SEND_HEADERS
    curl_slist_free_all(list);
#else
    (void)list;
#endif
}

/* The big locals of DownloadWithCurl(): on the heap, not on the stack */
typedef struct {
    char cache_path[1024];
} DownloadwithcurlWs_t;
static void DownloadwithcurlWs_t_Free(DownloadwithcurlWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Download function using libcurl with caching support
 * 
 * This function first checks the cache for the requested URL.
 * If found in cache, returns cached data. Otherwise downloads
 * and saves to cache.
 */
static bool DownloadWithCurl(const char* url, char** buffer, size_t* size, void* user_data) {
    DownloadwithcurlWs_t* ws __attribute__((cleanup(DownloadwithcurlWs_t_Free))) = Dmod_Malloc(sizeof(DownloadwithcurlWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    // Handle local file paths directly without curl
    if (IsLocalPath(url)) {
        return ReadLocalFile(url, buffer, size);
    }

    // Check cache first (manifests are cached)
    if (g_cache_enabled && GetCachePath(url, true, ws->cache_path, sizeof(ws->cache_path))) {
        if (IsCached(ws->cache_path)) {
            if (LoadFromCache(ws->cache_path, buffer, size)) {
                DMOD_LOG_VERBOSE("Using cached manifest: %s\n", url);
                return true;
            } else {
                DMOD_LOG_VERBOSE("Failed to load from cache, downloading...\n");
            }
        }
    }
    
    CURL* curl = curl_easy_init();
    if (!curl) {
        DMOD_LOG_ERROR("Failed to initialize curl\n");
        return false;
    }
    
    DownloadBuffer_t download = {0};
    
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "dmf-get/1.0");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    AuthList_t* auth_list;
    if (!ApplyAuthHeader(curl, url, &auth_list)) {
        curl_easy_cleanup(curl);
        return false;
    }
    
    CURLcode res = curl_easy_perform(curl);
    FreeAuthHeader(auth_list);
    
    if (res != CURLE_OK) {
        DMOD_LOG_ERROR("curl_easy_perform() failed: %s\n", curl_easy_strerror(res));
        Dmod_Free(download.data);
        curl_easy_cleanup(curl);
        return false;
    }
    
    long response_code;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);
    
    curl_easy_cleanup(curl);
    
    if (response_code != 200) {
        DMOD_LOG_ERROR("HTTP error %ld for URL: %s\n", response_code, url);
        Dmod_Free(download.data);
        return false;
    }
    
    // Save to cache
    if (g_cache_enabled && ws->cache_path[0] != '\0') {
        SaveToCache(ws->cache_path, download.data, download.size);
    }
    
    *buffer = download.data;
    *size = download.size;
    
    return true;
}

/**
 * @brief Download data from URL without caching (internal helper)
 * 
 * This is used by DownloadFile for package downloads that have their own caching logic.
 */
static bool DownloadWithCurlNoCache(const char* url, char** buffer, size_t* size) {
    CURL* curl = curl_easy_init();
    if (!curl) {
        DMOD_LOG_ERROR("Failed to initialize curl\n");
        return false;
    }
    
    DownloadBuffer_t download = {0};
    
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "dmf-get/1.0");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    AuthList_t* auth_list;
    if (!ApplyAuthHeader(curl, url, &auth_list)) {
        curl_easy_cleanup(curl);
        return false;
    }
    
    CURLcode res = curl_easy_perform(curl);
    FreeAuthHeader(auth_list);
    
    if (res != CURLE_OK) {
        DMOD_LOG_ERROR("curl_easy_perform() failed: %s\n", curl_easy_strerror(res));
        Dmod_Free(download.data);
        curl_easy_cleanup(curl);
        return false;
    }
    
    long response_code;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);
    
    curl_easy_cleanup(curl);
    
    if (response_code != 200) {
        DMOD_LOG_ERROR("HTTP error %ld for URL: %s\n", response_code, url);
        Dmod_Free(download.data);
        return false;
    }
    
    *buffer = download.data;
    *size = download.size;
    
    return true;
}

/* The big locals of DownloadFile(): on the heap, not on the stack */
typedef struct {
    char cache_path[1024];
} DownloadfileWs_t;
static void DownloadfileWs_t_Free(DownloadfileWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Download a file from URL to local path with caching
 * 
 * This function checks the cache for package files and uses cached
 * version if available. Otherwise downloads and saves to cache.
 */
static bool DownloadFile(const char* url, const char* output_path) {
    DownloadfileWs_t* ws __attribute__((cleanup(DownloadfileWs_t_Free))) = Dmod_Malloc(sizeof(DownloadfileWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    DMOD_LOG_INFO("Downloading: %s\n", url);

    // Handle local file paths directly without curl
    if (IsLocalPath(url)) {
        char* buffer = NULL;
        size_t size = 0;
        if (!ReadLocalFile(url, &buffer, &size)) {
            return false;
        }
        void* out = Dmod_FileOpen(output_path, "wb");
        if (!out) {
            DMOD_LOG_ERROR("Cannot create file: %s\n", output_path);
            Dmod_Free(buffer);
            return false;
        }
        size_t written = Dmod_FileWrite(buffer, 1, size, out);
        Dmod_FileClose(out);
        Dmod_Free(buffer);
        if (written != size) {
            DMOD_LOG_ERROR("Failed to write complete file: %s\n", output_path);
            return false;
        }
        DMOD_LOG_INFO("Copied local file: %s (%zu bytes)\n", output_path, size);
        return true;
    }

    char* buffer = NULL;
    size_t size = 0;
    
    // Check cache first (packages are cached)
    bool use_cache = g_cache_enabled && GetCachePath(url, false, ws->cache_path, sizeof(ws->cache_path));
    
    if (use_cache && IsCached(ws->cache_path)) {
        if (LoadFromCache(ws->cache_path, &buffer, &size)) {
            DMOD_LOG_VERBOSE("Using cached package: %s\n", url);
        } else {
            DMOD_LOG_VERBOSE("Failed to load from cache, downloading...\n");
            buffer = NULL;
            size = 0;
        }
    }
    
    // Download if not in cache or cache load failed
    if (!buffer) {
        // Use non-caching version to avoid double-caching
        if (!DownloadWithCurlNoCache(url, &buffer, &size)) {
            return false;
        }
        
        // Save to cache (package cache)
        if (use_cache) {
            SaveToCache(ws->cache_path, buffer, size);
        }
    }
    
    void* file = Dmod_FileOpen(output_path, "wb");
    if (!file) {
        DMOD_LOG_ERROR("Cannot create file: %s\n", output_path);
        Dmod_Free(buffer);
        return false;
    }
    
    size_t written = Dmod_FileWrite(buffer, 1, size, file);
    Dmod_FileClose(file);
    Dmod_Free(buffer);
    
    if (written != size) {
        DMOD_LOG_ERROR("Failed to write complete file: %s\n", output_path);
        return false;
    }
    
    DMOD_LOG_INFO("Downloaded: %s (%zu bytes)\n", output_path, size);
    return true;
}

/**
 * @brief Structure to track installation counts
 */
typedef struct {
    int success_count;
    int failed_count;
} InstallationCounts_t;

typedef enum {
    MODULE_VISIT_PROCESSING = 1,
    MODULE_VISIT_PROCESSED = 2
} ModuleVisitState_t;

typedef struct {
    char name[DMOD_MANIFEST_MAX_NAME_LEN];
    char version[DMOD_MANIFEST_MAX_VERSION_LEN];
    char screen[DMOD_SCREEN_MAX_LEN];
    ModuleVisitState_t state;
} ModuleVisitEntry_t;

static ModuleVisitEntry_t* g_module_visit_entries = NULL;
static size_t g_module_visit_count = 0;
static size_t g_module_visit_capacity = 0;

static int FindModuleVisitEntry(const char* module_name, const char* module_version, const char* screen) {
    const char* normalized_version = (module_version && module_version[0] != '\0') ? module_version : "";

    for (size_t index = 0; index < g_module_visit_count; index++) {
        if (strcmp(g_module_visit_entries[index].name, module_name) == 0 &&
            strcmp(g_module_visit_entries[index].version, normalized_version) == 0 &&
            strcmp(g_module_visit_entries[index].screen, screen ? screen : "") == 0) {
            return (int)index;
        }
    }

    return -1;
}

static bool EnsureModuleVisitCapacity(size_t required_capacity) {
    if (g_module_visit_capacity >= required_capacity) {
        return true;
    }

    size_t new_capacity = (g_module_visit_capacity == 0) ? 32 : g_module_visit_capacity * 2;
    while (new_capacity < required_capacity) {
        new_capacity *= 2;
    }

    ModuleVisitEntry_t* resized = (ModuleVisitEntry_t*)Dmod_Realloc(
        g_module_visit_entries, new_capacity * sizeof(ModuleVisitEntry_t));
    if (!resized) {
        return false;
    }

    g_module_visit_entries = resized;
    g_module_visit_capacity = new_capacity;
    return true;
}

static bool SetModuleVisitState(const char* module_name, const char* module_version, ModuleVisitState_t state, const char* screen) {
    const char* normalized_version = (module_version && module_version[0] != '\0') ? module_version : "";
    int existing_index = FindModuleVisitEntry(module_name, normalized_version, screen);

    if (existing_index >= 0) {
        g_module_visit_entries[existing_index].state = state;
        return true;
    }

    if (!EnsureModuleVisitCapacity(g_module_visit_count + 1)) {
        return false;
    }

    ModuleVisitEntry_t* entry = &g_module_visit_entries[g_module_visit_count];
    strncpy(entry->name, module_name, sizeof(entry->name) - 1);
    entry->name[sizeof(entry->name) - 1] = '\0';
    strncpy(entry->version, normalized_version, sizeof(entry->version) - 1);
    entry->version[sizeof(entry->version) - 1] = '\0';
    strcpy(entry->screen, screen ? screen : "");
    entry->state = state;
    g_module_visit_count++;
    return true;
}

static bool GetModuleVisitState(const char* module_name, const char* module_version, ModuleVisitState_t* out_state, const char* screen) {
    int existing_index = FindModuleVisitEntry(module_name, module_version, screen);
    if (existing_index < 0) {
        return false;
    }

    *out_state = g_module_visit_entries[existing_index].state;
    return true;
}

static void RemoveModuleVisitEntry(const char* module_name, const char* module_version, const char* screen) {
    int existing_index = FindModuleVisitEntry(module_name, module_version, screen);
    if (existing_index < 0) {
        return;
    }

    size_t remove_index = (size_t)existing_index;
    if (remove_index + 1 < g_module_visit_count) {
        memmove(&g_module_visit_entries[remove_index],
                &g_module_visit_entries[remove_index + 1],
                (g_module_visit_count - remove_index - 1) * sizeof(ModuleVisitEntry_t));
    }
    g_module_visit_count--;
}

static int FinalizeModuleDownload(const char* module_name, const char* module_version, int result, const char* screen) {
    if (result == 0) {
        if (!SetModuleVisitState(module_name, module_version, MODULE_VISIT_PROCESSED, screen)) {
            DMOD_LOG_WARN("Failed to persist processed state for %s%s%s\n",
                          module_name,
                          (module_version && module_version[0] != '\0') ? "@" : "",
                          (module_version && module_version[0] != '\0') ? module_version : "");
        }
    } else {
        RemoveModuleVisitEntry(module_name, module_version, screen);
    }
    return result;
}

// Forward declarations
static int DownloadModule(const char* module_name, const char* module_version,
                          Dmod_ManifestContext_t* manifest_ctx, 
                          const char* output_dir, const char* tools_name,
                          const char* arch_name, const char* cpu_name,
                          const char* cpu_family, const char* preferred_type,
                          bool download_dependencies, const char* default_manifest,
                          bool ignore_missing, bool skip_dmod_ver_check,
                          bool mini_mode, bool auto_accept_license, 
                          InstallationCounts_t* counts, const char* screen);

static int InstallBuiltin(const Dmod_DependencyEntry_t* dep_entry, Dmod_ManifestContext_t* manifest_ctx,
                          const char* tools_name, const char* arch_name, const char* cpu_name,
                          const char* cpu_family, InstallationCounts_t* counts);

static Dmod_ManifestContext_t* GetContextForModule(
    Dmod_ManifestContext_t* primary_ctx,
    Dmod_ManifestContext_t** fallback_ctx,
    const char* primary_path,
    const char* module_name,
    const char* module_version,
    const char* tools_name,
    const char* arch_name,
    const char* cpu_name,
    const char* cpu_family,
    bool no_fallback);

/**
 * @brief Sanitize path for use in shell commands
 * 
 * Checks that the path doesn't contain characters that could be used for
 * command injection (quotes, semicolons, pipes, etc.)
 * 
 * @param path Path to validate
 * @return true if path is safe, false otherwise
 */
static bool IsPathSafe(const char* path) {
    if (!path) return false;
    
    // Check for dangerous characters
    const char* dangerous = "'\";|&$`<>(){}[]!\\*?";
    for (const char* p = path; *p; p++) {
        if (strchr(dangerous, *p)) {
            return false;
        }
    }
    
    // Path should not start with - (to avoid being interpreted as option)
    if (path[0] == '-') {
        return false;
    }
    
    return true;
}

/**
 * @brief Get the numeric components of the configured DMOD release
 */
static void GetCurrentDmodVersion(Dmod_SemanticVersion_t* version) {
    version->major = dmod_VERSION_MAJOR;
    version->minor = dmod_VERSION_MINOR;
    version->patch = dmod_VERSION_PATCH;
}

/**
 * Base directory for views (set by --views-dir or DMOD_VIEWS_DIR); when NULL
 * the views go to <output_dir>/views. ${views_dir} in a .dmr file resolves to
 * <base>/<module>, so every module gets its own directory and views of
 * different modules never overwrite each other.
 */
static const char* g_views_dir = NULL;

/*
 * Base directory for icons (set by --icons-dir or DMOD_ICONS_DIR); when NULL the icons go to <package dir or output dir>/icons.
 * ${icons_dir} in a .dmr file resolves to it, so the icon of a module is <base>/<module>.dmvi, and an icon variant (a size,
 * [variant=NAME]) <base>/NAME/<module>.dmvi: a launcher finds the icon of a module by its name.
 */
static const char* g_icons_dir = NULL;

// The screen the icons are chosen for (--screen, DMOD_SCREEN); NULL: the default icons
static const char* g_screen = NULL;

// Optional base directory for license resources, shared by all dependencies.
// When unset, preserve the destinations declared by the package's .dmr file.
static const char* g_license_dir = NULL;

// Optional installation root for package resources and metadata. Module binaries
// still go to output_dir; unset preserves the existing combined layout.
static const char* g_package_dir = NULL;

/*
 * Directory of the libraries of the system ("@builtin" entries of a .dmd: the "lib" resource and the headers of a package, which the
 * binary that loads the modules links - see dmod_link_builtin): <dir>/<module>/lib/lib<module>.a and <dir>/<module>/include. Set by
 * --builtin-dir, DMOD_BUILTIN_DIR or the "builtin" command; when NULL such entries are only reported, never installed: a library of the
 * system is not something to put next to the modules.
 */
static const char* g_builtin_dir = NULL;

/* The libraries of the system installed to g_builtin_dir in this run (listed in <dir>/builtin.dmd at the end) */
typedef struct {
    char name[DMOD_DEPENDENCIES_MAX_NAME_LEN];
    char version[DMOD_DEPENDENCIES_MAX_VERSION_LEN];
} BuiltinRecord_t;
#define MAX_BUILTIN_RECORDS 64
static BuiltinRecord_t* g_builtin_records = NULL;
static size_t g_builtin_record_count = 0;

/* The big locals of InitInstallResourceContext(): on the heap, not on the stack */
typedef struct {
    char module_views_dir[DMOD_RESOURCE_MAX_PATH_LEN];
    char icons_dir[DMOD_RESOURCE_MAX_PATH_LEN];
} InitinstallresourcecontextWs_t;
static void InitinstallresourcecontextWs_t_Free(InitinstallresourcecontextWs_t** ws) { Dmod_Free(*ws); }

/**
 * Create a resource context for installing a module and hand it the views
 * and the icons directory, so that .dmr entries using ${views_dir} and ${icons_dir} resolve.
 */
static Dmod_ResourceContext_t* InitInstallResourceContext(const char* output_dir, const char* module_name) {
    InitinstallresourcecontextWs_t* ws __attribute__((cleanup(InitinstallresourcecontextWs_t_Free))) = Dmod_Malloc(sizeof(InitinstallresourcecontextWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return NULL;
    }
    Dmod_ResourceContext_t* ctx = Dmod_Resource_Init(output_dir, module_name, NULL, NULL, NULL, NULL);
    if (ctx) {
        if (g_views_dir) {
            Dmod_SnPrintf(ws->module_views_dir, sizeof(ws->module_views_dir), "%s/%s", g_views_dir, module_name);
        } else if (output_dir[0] != '\0') {
            Dmod_SnPrintf(ws->module_views_dir, sizeof(ws->module_views_dir), "%s/views/%s", output_dir, module_name);
        } else {
            Dmod_SnPrintf(ws->module_views_dir, sizeof(ws->module_views_dir), "views/%s", module_name);
        }
        Dmod_Resource_SetViewsDir(ctx, ws->module_views_dir);

        // Icons: one flat directory for all the modules (<base>/<module>.dmvi, <base>/<variant>/<module>.dmvi)
        if (g_icons_dir) {
            Dmod_SnPrintf(ws->icons_dir, sizeof(ws->icons_dir), "%s", g_icons_dir);
        } else if (output_dir[0] != '\0') {
            Dmod_SnPrintf(ws->icons_dir, sizeof(ws->icons_dir), "%s/icons", output_dir);
        } else {
            Dmod_SnPrintf(ws->icons_dir, sizeof(ws->icons_dir), "icons");
        }
        Dmod_Resource_SetIconsDir(ctx, ws->icons_dir);
    }
    return ctx;
}


/**
 * @brief Detect and strip an accidental trailing "/<module_name>" (or an
 *        exact match) from an output directory before it's used as the
 *        ${destination} base for .dmr resource resolution.
 *
 * Every .dmr resource entry already scopes its own destination by ${module}
 * (e.g. "docs=./docs => ${destination}/${module}/docs" - see any real
 * module's .dmr), so passing an output_dir that is *itself* already
 * module-scoped (e.g. "<dmf_dir>/<module>/docs", built by a caller that
 * didn't realize the .dmr does this too) makes the module name - and/or a
 * path segment like "docs" - appear twice in the final installed path
 * (e.g. "<dmf_dir>/<module>/docs/<module>/docs"). This guards every
 * Dmod_Resource_Init() call site against that class of bug, regardless of
 * how output_dir was computed by the caller.
 *
 * @param safe_output_dir Buffer to receive the corrected path.
 * @param safe_output_dir_size Size of safe_output_dir.
 * @param output_dir Original output_dir passed by the caller.
 * @param module_name Module name to check for.
 */
static void NormalizeResourceOutputDir(char* safe_output_dir, size_t safe_output_dir_size,
                                        const char* output_dir, const char* module_name) {
    Dmod_SnPrintf(safe_output_dir, safe_output_dir_size, "%s", output_dir ? output_dir : "");

    size_t dir_len = strlen(safe_output_dir);
    size_t module_len = module_name ? strlen(module_name) : 0;

    if (dir_len == 0 || module_len == 0 || dir_len < module_len) {
        return;
    }

    // Strip a trailing slash, if any, so the suffix check below is exact
    if (safe_output_dir[dir_len - 1] == '/') {
        safe_output_dir[dir_len - 1] = '\0';
        dir_len--;
    }

    bool exact_match = (dir_len == module_len) &&
                        (strcmp(safe_output_dir, module_name) == 0);
    bool suffix_match = (dir_len > module_len) &&
                         (safe_output_dir[dir_len - module_len - 1] == '/') &&
                         (strcmp(safe_output_dir + dir_len - module_len, module_name) == 0);

    if (exact_match || suffix_match) {
        DMOD_LOG_WARN("Output directory '%s' already ends with module name '%s' - "
                      ".dmr resource entries add '%s' themselves, so this would "
                      "duplicate it in the installed path. Stripping the "
                      "trailing '/%s' automatically.\n",
                      output_dir, module_name, module_name, module_name);
        if (exact_match) {
            safe_output_dir[0] = '\0';
        } else {
            safe_output_dir[dir_len - module_len - 1] = '\0';
        }
    }
}

/**
 * Resolve the resource root for a normal module installation. An explicit
 * package directory is used verbatim, even when its last component is the
 * module name. The dedicated headers/docs/lib commands keep their own -o.
 */
static void GetInstallResourceOutputDir(char* path, size_t path_size,
                                        const char* output_dir, const char* module_name) {
    if (g_package_dir) {
        Dmod_SnPrintf(path, path_size, "%s", g_package_dir);
    } else {
        NormalizeResourceOutputDir(path, path_size, output_dir, module_name);
    }
}

/* The big locals of InstallIcons(): on the heap, not on the stack */
typedef struct {
    Dmod_ResourceEntry_t e;
    char source[1024];
    char parent[1024];
} InstalliconsWs_t;
static void InstalliconsWs_t_Free(InstalliconsWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Extract specific resource (headers, docs, or lib) from ZIP file
 *
 * @param zip_path Path to the ZIP file
 * @param output_dir Directory to copy the extracted resource to
 * @param module_name Module name to search for
 * @param resource_key Resource key to extract ("inc" for headers, "docs" for documentation, "lib" for static library)
 * @return true if extraction succeeded and resource was found and copied
 */
/**
 * @brief The icons of a module, from its unpacked package: the "icon" resources of its .dmr that the screen selects
 *        (the default icon, a variant, each the screen's own when the package has one) to <icons_dir>/[<variant>/]<module>.dmvi
 *
 * @return true when at least one icon was installed
 */
static bool InstallIcons(const char* extract_dir, const char* dmr_file, const char* icons_dir, const char* module_name) {
    InstalliconsWs_t* ws __attribute__((cleanup(InstalliconsWs_t_Free))) = Dmod_Malloc(sizeof(InstalliconsWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    Dmod_ResourceContext_t* ctx = Dmod_Resource_Init(icons_dir, module_name, NULL, NULL, NULL, NULL);
    if (!ctx) {
        return false;
    }
    Dmod_Resource_SetIconsDir(ctx, icons_dir);
    if (!Dmod_Resource_ParseFile(ctx, dmr_file)) {
        DMOD_LOG_ERROR("Failed to parse resource file: %s\n", Dmod_Resource_GetError(ctx));
        Dmod_Resource_Free(ctx);
        return false;
    }
    Dmod_Resource_SelectIcons(ctx, g_screen);

    size_t installed = 0;
    bool failed = false;
    for (size_t i = 0; i < Dmod_Resource_GetEntryCount(ctx); i++) {
        if (!Dmod_Resource_GetEntry(ctx, i, &ws->e) || strcmp(ws->e.key, "icon") != 0 || !ws->e.selected) {
            continue;
        }
        Dmod_SnPrintf(ws->source, sizeof(ws->source), "%s/%s", extract_dir, ws->e.source);
        if (!IsPathSafe(ws->source) || !IsPathSafe(ws->e.destination) || !DmfFs_IsFile(ws->source)) {
            DMOD_LOG_ERROR("Invalid or missing icon %s => %s\n", ws->e.source, ws->e.destination);
            failed = true;
            continue;
        }
        Dmod_SnPrintf(ws->parent, sizeof(ws->parent), "%s", ws->e.destination);
        char* slash = strrchr(ws->parent, '/');
            if (slash) {
            *slash = '\0';
            if (DmfFs_MakeDirs(ws->parent) != 0) {
                DMOD_LOG_ERROR("Failed to create the icon directory: %s\n", ws->parent);
                failed = true;
                continue;
            }
        }
        if (DmfFs_CopyFile(ws->source, ws->e.destination) != 0) {
            DMOD_LOG_ERROR("Failed to install the icon %s\n", ws->e.destination);
            failed = true;
            continue;
        }
        DMOD_LOG_INFO("  Icon%s%s installed: %s\n", ws->e.variant[0] ? " " : "", ws->e.variant, ws->e.destination);
        installed++;
    }
    Dmod_Resource_Free(ctx);
    if (installed == 0 && !failed) {
        DMOD_LOG_ERROR("%s has no icon%s%s\n", module_name, g_screen ? " for the screen " : "", g_screen ? g_screen : "");
    }
    return installed > 0 && !failed;
}

/* The big locals of ExtractResourceFromZip(): on the heap, not on the stack */
typedef struct {
    char extract_dir[512];
    char extract_name[256];
    char dmr_file[512];
    char expected_dmr[256];
    char source_path[1024];
    char destination_path[1024];
    char safe_output_dir[1024];
    Dmod_ResourceEntry_t res_entry;
    char mkdir_target[1024];
} ExtractresourcefromzipWs_t;
static void ExtractresourcefromzipWs_t_Free(ExtractresourcefromzipWs_t** ws) { Dmod_Free(*ws); }

static bool ExtractResourceFromZip(const char* zip_path, const char* output_dir,
                                   const char* module_name, const char* resource_key) {
    ExtractresourcefromzipWs_t* ws __attribute__((cleanup(ExtractresourcefromzipWs_t_Free))) = Dmod_Malloc(sizeof(ExtractresourcefromzipWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    // Create temporary extraction directory (DMOD_TMP_DIR, TMPDIR or /tmp)
    Dmod_SnPrintf(ws->extract_name, sizeof(ws->extract_name), "dmod_extract_%s", module_name);
    if (DmfFs_MakeTempDir(ws->extract_name, ws->extract_dir, sizeof(ws->extract_dir)) != 0) {
        DMOD_LOG_ERROR("Failed to create a temporary directory in %s\n", DmfFs_TempDir());
        return false;
    }
    
    // Validate paths for safety
    if (!IsPathSafe(zip_path) || !IsPathSafe(output_dir)) {
        DMOD_LOG_ERROR("Invalid path detected (contains unsafe characters)\n");
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    // Use system unzip command
    
    int result = DmfFs_Unzip(zip_path, ws->extract_dir);
    if (result != 0) {
        DMOD_LOG_ERROR("Failed to extract ZIP file: %s\n", zip_path);
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    DMOD_LOG_VERBOSE("Extracted ZIP to temporary directory\n");
    
    // Look for .dmr file first
    ws->dmr_file[0] = '\0';
    void* dir = Dmod_OpenDir(ws->extract_dir);
    if (dir) {
        const char* entry_name;
        while ((entry_name = Dmod_ReadDir(dir)) != NULL) {
            if (strcmp(entry_name, ".") == 0 || strcmp(entry_name, "..") == 0) {
                continue;
            }
            
            size_t len = strlen(entry_name);
            bool is_dmr = (len > 4 && strcmp(entry_name + len - 4, ".dmr") == 0);
            
            if (is_dmr) {
                Dmod_SnPrintf(ws->expected_dmr, sizeof(ws->expected_dmr), "%s.dmr", module_name);
                if (strcmp(entry_name, ws->expected_dmr) == 0) {
                    Dmod_SnPrintf(ws->dmr_file, sizeof(ws->dmr_file), "%s/%s", ws->extract_dir, entry_name);
                    DMOD_LOG_INFO("Found resource file: %s\n", entry_name);
                    break;
                }
            }
        }
        Dmod_CloseDir(dir);
    }
    
    // The icons of a module are all of its icon resources the screen selects: the .dmr says where each goes
    if (strcmp(resource_key, "icon") == 0) {
        bool icons_ok = ws->dmr_file[0] != '\0' && InstallIcons(ws->extract_dir, ws->dmr_file, output_dir, module_name);
        DmfFs_RemoveTree(ws->extract_dir);
        if (ws->dmr_file[0] == '\0') {
            DMOD_LOG_ERROR("%s has no resource file (.dmr), so no icon\n", module_name);
        }
        return icons_ok;
    }

    ws->source_path[0] = '\0';
    ws->destination_path[0] = '\0';
    bool found_resource = false;

    NormalizeResourceOutputDir(ws->safe_output_dir, sizeof(ws->safe_output_dir), output_dir, module_name);

    // Try to get resource path from .dmr file
    if (ws->dmr_file[0] != '\0') {
        DMOD_LOG_INFO("Reading resource path from .dmr file\n");
        Dmod_ResourceContext_t* res_ctx = InitInstallResourceContext(ws->safe_output_dir, module_name);
        if (res_ctx) {
            if (Dmod_Resource_ParseFile(res_ctx, ws->dmr_file)) {
                size_t res_count = Dmod_Resource_GetEntryCount(res_ctx);
                for (size_t i = 0; i < res_count; i++) {
                    if (Dmod_Resource_GetEntry(res_ctx, i, &ws->res_entry)) {
                        if (strcmp(ws->res_entry.key, resource_key) == 0) {
                            // Build full source path
                            Dmod_SnPrintf(ws->source_path, sizeof(ws->source_path), "%s/%s",
                                        ws->extract_dir, ws->res_entry.source);
                            // Store the resolved destination from DMR
                            Dmod_SnPrintf(ws->destination_path, sizeof(ws->destination_path), "%s", ws->res_entry.destination);
                            found_resource = true;
                            DMOD_LOG_INFO("Found %s resource in .dmr: %s => %s\n",
                                        resource_key, ws->res_entry.source, ws->res_entry.destination);
                            break;
                        }
                    }
                }
            }
            Dmod_Resource_Free(res_ctx);
        }
    }
    
    // Fall back to standard structure: <module>/<resource_key>
    if (!found_resource) {
        DMOD_LOG_INFO("No .dmr file or resource not found in .dmr, using default structure\n");
        Dmod_SnPrintf(ws->source_path, sizeof(ws->source_path), "%s/%s/%s", 
                    ws->extract_dir, module_name, resource_key);
        // Use output_dir as destination when no DMR entry found
        Dmod_SnPrintf(ws->destination_path, sizeof(ws->destination_path), "%s", ws->safe_output_dir);
    }
    
    // Validate destination path for safety
    if (!IsPathSafe(ws->destination_path)) {
        DMOD_LOG_ERROR("Invalid destination path detected (contains unsafe characters)\n");
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    // Check if source exists
    bool source_is_dir = DmfFs_IsDir(ws->source_path);
    if (!source_is_dir && !DmfFs_IsFile(ws->source_path)) {
        DMOD_LOG_ERROR("Resource '%s' not found in package at: %s\n", resource_key, ws->source_path);
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    // Ensure output directory exists. When the resource is a single file (e.g. a
    // "lib" entry pointing at a specific .a file), ws->destination_path names the file
    // itself, not a directory - create its parent directory instead of the file
    // path, otherwise a directory would be created where the file should go.
    if (source_is_dir) {
        Dmod_SnPrintf(ws->mkdir_target, sizeof(ws->mkdir_target), "%s", ws->destination_path);
    } else {
        Dmod_SnPrintf(ws->mkdir_target, sizeof(ws->mkdir_target), "%s", ws->destination_path);
        char* last_slash = strrchr(ws->mkdir_target, '/');
        if (last_slash) {
            *last_slash = '\0';
        } else {
            Dmod_SnPrintf(ws->mkdir_target, sizeof(ws->mkdir_target), ".");
        }
    }

    int mkdir_result = DmfFs_MakeDirs(ws->mkdir_target);
    if (mkdir_result != 0) {
        DMOD_LOG_ERROR("Failed to create output directory: %s\n", ws->mkdir_target);
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    // Copy the resource
    // A directory is copied by its contents (not the directory itself), to avoid a nested structure
    int cp_result = source_is_dir ? DmfFs_CopyTree(ws->source_path, ws->destination_path)
                                             : DmfFs_CopyFile(ws->source_path, ws->destination_path);
    if (cp_result == 0) {
        DMOD_LOG_INFO("Resource '%s' installed successfully to: %s\n", resource_key, ws->destination_path);
    } else {
        DMOD_LOG_ERROR("Failed to install resource '%s'\n", resource_key);
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    // Clean up temp directory
    DmfFs_RemoveTree(ws->extract_dir);
    
    return true;
}

/* The big locals of CopyConfigurationFile(): on the heap, not on the stack */
typedef struct {
    char substituted_config_path[DMOD_MAX_PATH_LEN];
    char substituted_dest_name[DMOD_MAX_PATH_LEN];
    char safe_output_dir[DMOD_MAX_PATH_LEN];
    char dmr_path[DMOD_MAX_PATH_LEN];
    char config_source[DMOD_MAX_PATH_LEN];
    Dmod_ResourceEntry_t res_entry;
    char config_path_plural[DMOD_MAX_PATH_LEN];
    char config_dest[DMOD_MAX_PATH_LEN];
    char module_subdir[DMOD_MAX_PATH_LEN];
    char dest_parent[DMOD_MAX_PATH_LEN];
} CopyconfigurationfileWs_t;
static void CopyconfigurationfileWs_t_Free(CopyconfigurationfileWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Copy configuration file from module package to specified destination
 * 
 * @param module_name Name of the module
 * @param config_path Relative path to configuration file within module's config directory
 * @param output_dir Output directory where module was installed
 * @param config_dest_dir Destination directory for the configuration file
 * @param custom_dest_name Optional custom destination filename (can be NULL)
 * @return true if configuration file was copied successfully, false otherwise
 */
static bool CopyConfigurationFile(const char* module_name, const char* config_path,
                                  const char* output_dir, const char* config_dest_dir,
                                  const char* custom_dest_name) {
    CopyconfigurationfileWs_t* ws __attribute__((cleanup(CopyconfigurationfileWs_t_Free))) = Dmod_Malloc(sizeof(CopyconfigurationfileWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    if (!module_name || !config_path || !output_dir || !config_dest_dir) {
        DMOD_LOG_ERROR("Invalid parameters for configuration file copy\n");
        return false;
    }
    
    // Substitute variables in config_path
    if (!SubstituteConfigVariables(config_path, ws->substituted_config_path, sizeof(ws->substituted_config_path))) {
        DMOD_LOG_ERROR("Failed to substitute variables in config path: %s\n", config_path);
        return false;
    }
    
    // Also substitute variables in custom_dest_name if provided
    const char* final_dest_name = NULL;
    if (custom_dest_name && custom_dest_name[0] != '\0') {
        if (!SubstituteConfigVariables(custom_dest_name, ws->substituted_dest_name, sizeof(ws->substituted_dest_name))) {
            DMOD_LOG_ERROR("Failed to substitute variables in custom destination name: %s\n", custom_dest_name);
            return false;
        }
        final_dest_name = ws->substituted_dest_name;
    }
    
    DMOD_LOG_INFO("Looking for configuration file: %s for module: %s\n", ws->substituted_config_path, module_name);

    GetInstallResourceOutputDir(ws->safe_output_dir, sizeof(ws->safe_output_dir), output_dir, module_name);

    // First, check if the module has a .dmr file in the output directory
    Dmod_SnPrintf(ws->dmr_path, sizeof(ws->dmr_path), "%s/%s.dmr", ws->safe_output_dir, module_name);

    ws->config_source[0] = '\0';

    // Try to find config directory path from .dmr file
    if (Dmod_Access(ws->dmr_path, DMOD_R_OK) == 0) {
        Dmod_ResourceContext_t* res_ctx = InitInstallResourceContext(ws->safe_output_dir, module_name);
        if (res_ctx) {
            if (Dmod_Resource_ParseFile(res_ctx, ws->dmr_path)) {
                size_t res_count = Dmod_Resource_GetEntryCount(res_ctx);
                for (size_t i = 0; i < res_count; i++) {
                    if (Dmod_Resource_GetEntry(res_ctx, i, &ws->res_entry)) {
                        // Look for "config" resource entry
                        if (strcmp(ws->res_entry.key, "config") == 0 || 
                            strcmp(ws->res_entry.key, "configs") == 0) {
                            // Build full path: destination from .dmr + substituted config_path
                            Dmod_SnPrintf(ws->config_source, sizeof(ws->config_source), "%s/%s", 
                                        ws->res_entry.destination, ws->substituted_config_path);
                            DMOD_LOG_INFO("Found config directory in .dmr: %s\n", ws->res_entry.destination);
                            break;
                        }
                    }
                }
            }
            Dmod_Resource_Free(res_ctx);
        }
    }
    
    // If not found in .dmr, try default locations: output_dir/module_name/configs/ and output_dir/module_name/config/
    if (ws->config_source[0] == '\0') {
        // Try "configs" first (plural - common convention)
        Dmod_SnPrintf(ws->config_path_plural, sizeof(ws->config_path_plural), "%s/%s/configs/%s",
                    ws->safe_output_dir, module_name, ws->substituted_config_path);
        
        if (Dmod_Access(ws->config_path_plural, DMOD_R_OK) == 0) {
            Dmod_SnPrintf(ws->config_source, sizeof(ws->config_source), "%s", ws->config_path_plural);
            DMOD_LOG_INFO("Using default config location: %s\n", ws->config_source);
        } else {
            // Fall back to "config" (singular)
            Dmod_SnPrintf(ws->config_source, sizeof(ws->config_source), "%s/%s/config/%s",
                        ws->safe_output_dir, module_name, ws->substituted_config_path);
            DMOD_LOG_INFO("Using default config location: %s\n", ws->config_source);
        }
    }
    
    // Validate paths for safety - prevents command injection through shell metacharacters
    if (!IsPathSafe(ws->config_source) || !IsPathSafe(config_dest_dir)) {
        DMOD_LOG_ERROR("Invalid configuration path (contains unsafe characters)\n");
        return false;
    }
    
    // Check if source file exists
    if (Dmod_Access(ws->config_source, DMOD_R_OK) != 0) {
        DMOD_LOG_ERROR("Configuration file not found: %s\n", ws->config_source);
        return false;
    }
    
    // Build full destination path
    
    if (final_dest_name && final_dest_name[0] != '\0') {
        // Use custom destination filename (no module subdirectory)
        Dmod_SnPrintf(ws->config_dest, sizeof(ws->config_dest), "%s/%s", config_dest_dir, final_dest_name);
    } else {
        // Default: use module_name/filename pattern
        // Extract filename from substituted_config_path
        const char* filename = strrchr(ws->substituted_config_path, '/');
        if (filename) {
            filename++; // Skip the '/'
        } else {
            filename = ws->substituted_config_path;
        }
        
        // Create module subdirectory path
        Dmod_SnPrintf(ws->module_subdir, sizeof(ws->module_subdir), "%s/%s", config_dest_dir, module_name);
        
        // Validate module subdir path
        if (!IsPathSafe(ws->module_subdir)) {
            DMOD_LOG_ERROR("Invalid module subdirectory path (contains unsafe characters)\n");
            return false;
        }
        
        // Create module subdirectory
        int mkdir_result = DmfFs_MakeDirs(ws->module_subdir);
        if (mkdir_result != 0) {
            DMOD_LOG_ERROR("Failed to create module subdirectory: %s\n", ws->module_subdir);
            return false;
        }
        
        Dmod_SnPrintf(ws->config_dest, sizeof(ws->config_dest), "%s/%s", ws->module_subdir, filename);
    }
    
    // Validate destination path
    if (!IsPathSafe(ws->config_dest)) {
        DMOD_LOG_ERROR("Invalid destination path (contains unsafe characters)\n");
        return false;
    }
    
    // Create destination directory if needed (parent of config_dest)
    strncpy(ws->dest_parent, ws->config_dest, sizeof(ws->dest_parent) - 1);
    ws->dest_parent[sizeof(ws->dest_parent) - 1] = '\0';
    
    char* last_slash = strrchr(ws->dest_parent, '/');
    if (last_slash) {
        *last_slash = '\0';
        
        if (!IsPathSafe(ws->dest_parent)) {
            DMOD_LOG_ERROR("Invalid parent directory path (contains unsafe characters)\n");
            return false;
        }
        
        int mkdir_result = DmfFs_MakeDirs(ws->dest_parent);
        if (mkdir_result != 0) {
            DMOD_LOG_ERROR("Failed to create configuration destination directory: %s\n", ws->dest_parent);
            return false;
        }
    }
    
    // Copy the configuration file
    // Note: Using system() with validated paths is consistent with the codebase pattern
    
    int cp_result = DmfFs_CopyFile(ws->config_source, ws->config_dest);
    if (cp_result == 0) {
        DMOD_LOG_INFO("Configuration file copied successfully to: %s\n", ws->config_dest);
        return true;
    } else {
        DMOD_LOG_ERROR("Failed to copy configuration file\n");
        return false;
    }
}

/* The big locals of DisplayLicense(): on the heap, not on the stack */
typedef struct {
    char buffer[1024];
} DisplaylicenseWs_t;
static void DisplaylicenseWs_t_Free(DisplaylicenseWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Display license file content to the user
 * 
 * @param license_path Path to the license file
 */
static void DisplayLicense(const char* license_path) {
    DisplaylicenseWs_t* ws __attribute__((cleanup(DisplaylicenseWs_t_Free))) = Dmod_Malloc(sizeof(DisplaylicenseWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return;
    }
    void* file = Dmod_FileOpen(license_path, "r");
    if (!file) {
        DMOD_LOG_ERROR("Failed to open license file: %s\n", license_path);
        return;
    }
    
    Dmod_Printf("\n");
    Dmod_Printf("================================================================================\n");
    Dmod_Printf("LICENSE\n");
    Dmod_Printf("================================================================================\n");
    
    while (Dmod_FileReadLine(ws->buffer, sizeof(ws->buffer), file)) {
        Dmod_Printf("%s", ws->buffer);
    }
    
    Dmod_Printf("================================================================================\n");
    Dmod_Printf("\n");
    
    Dmod_FileClose(file);
}

/**
 * @brief Prompt user to accept license
 * 
 * @return true if user accepts (y/Y), false otherwise
 */
static bool PromptLicenseAcceptance(void) {
    Dmod_Printf("Do you accept the license terms? [y/N]: ");
#if DMOD_SYSTEM_EN == ON
    fflush(stdout);     // the SAL of the tool prints through stdio; a module writes to its stream at once
#endif
    
    char response[10];
    if (Dmod_FileReadLine(response, sizeof(response), DMOD_STDIN) == NULL) {
        return false;  // Error reading input
    }
    
    // Trim newline
    size_t len = strlen(response);
    if (len > 0 && response[len - 1] == '\n') {
        response[len - 1] = '\0';
    }
    
    // Accept only 'y' or 'Y'
    if (strcmp(response, "y") == 0 || strcmp(response, "Y") == 0) {
        return true;
    }
    
    return false;
}

/* The big locals of CheckLicenseAcceptance(): on the heap, not on the stack */
typedef struct {
    char dmr_file[512];
    char expected_dmr[256];
    char license_source[1024];
    char safe_output_dir[1024];
    Dmod_ResourceEntry_t res_entry;
} ChecklicenseacceptanceWs_t;
static void ChecklicenseacceptanceWs_t_Free(ChecklicenseacceptanceWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Check and handle license acceptance for a module
 * 
 * @param extract_dir Temporary directory where ZIP was extracted
 * @param module_name Module name
 * @param output_dir Output directory for the module
 * @param auto_accept If true, automatically accept license without prompting
 * @return true if license is accepted or not found, false if rejected
 */
static bool CheckLicenseAcceptance(const char* extract_dir, const char* module_name,
                                   const char* output_dir, bool auto_accept) {
    ChecklicenseacceptanceWs_t* ws __attribute__((cleanup(ChecklicenseacceptanceWs_t_Free))) = Dmod_Malloc(sizeof(ChecklicenseacceptanceWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    // Look for .dmr file to find license path
    ws->dmr_file[0] = '\0';
    void* dir = Dmod_OpenDir(extract_dir);
    if (dir) {
        const char* entry_name;
        while ((entry_name = Dmod_ReadDir(dir)) != NULL) {
            if (strcmp(entry_name, ".") == 0 || strcmp(entry_name, "..") == 0) {
                continue;
            }
            
            size_t len = strlen(entry_name);
            bool is_dmr = (len > 4 && strcmp(entry_name + len - 4, ".dmr") == 0);
            
            if (is_dmr) {
                Dmod_SnPrintf(ws->expected_dmr, sizeof(ws->expected_dmr), "%s.dmr", module_name);
                if (strcmp(entry_name, ws->expected_dmr) == 0) {
                    Dmod_SnPrintf(ws->dmr_file, sizeof(ws->dmr_file), "%s/%s", extract_dir, entry_name);
                    break;
                }
            }
        }
        Dmod_CloseDir(dir);
    }
    
    // If no .dmr file found, no license to check
    if (ws->dmr_file[0] == '\0') {
        return true;
    }
    
    // Parse .dmr file to find license resource
    ws->license_source[0] = '\0';
    GetInstallResourceOutputDir(ws->safe_output_dir, sizeof(ws->safe_output_dir), output_dir, module_name);
    Dmod_ResourceContext_t* res_ctx = InitInstallResourceContext(ws->safe_output_dir, module_name);
    if (res_ctx) {
        if (Dmod_Resource_ParseFile(res_ctx, ws->dmr_file)) {
            size_t res_count = Dmod_Resource_GetEntryCount(res_ctx);
            for (size_t i = 0; i < res_count; i++) {
                if (Dmod_Resource_GetEntry(res_ctx, i, &ws->res_entry)) {
                    if (strcmp(ws->res_entry.key, "license") == 0) {
                        // Found license entry
                        Dmod_SnPrintf(ws->license_source, sizeof(ws->license_source), "%s/%s", 
                                    extract_dir, ws->res_entry.source);
                        break;
                    }
                }
            }
        }
        Dmod_Resource_Free(res_ctx);
    }
    
    // If no license found in .dmr, no license to check
    if (ws->license_source[0] == '\0') {
        return true;
    }
    
    // Check if license file exists
    if (Dmod_Access(ws->license_source, DMOD_R_OK) != 0) {
        DMOD_LOG_WARN("License file specified in .dmr but not found: %s\n", ws->license_source);
        return true;  // Continue installation if license file is missing
    }
    
    // If auto-accept is enabled, skip prompt
    if (auto_accept) {
        DMOD_LOG_INFO("License found - automatically accepting (--yes flag)\n");
        return true;
    }
    
    // Display license and prompt for acceptance
    DisplayLicense(ws->license_source);
    
    if (PromptLicenseAcceptance()) {
        DMOD_LOG_INFO("License accepted\n");
        return true;
    } else {
        DMOD_LOG_INFO("License rejected - installation cancelled\n");
        return false;
    }
}

/**
 * @brief Remove module files of the non-selected type from a directory tree
 * 
 * A file of the skipped type (e.g. "cat.dmf") is removed only when its
 * counterpart of the selected type (e.g. "cat.dmfc") exists next to it, so
 * modules provided in only one form are kept.
 * 
 * @param dir Directory to clean up (searched recursively)
 * @param selected_type Module file type to keep ("dmf" or "dmfc")
 * @param skipped_type Module file type to remove ("dmf" or "dmfc")
 */
static void RemoveSkippedModuleFiles(const char* dir, const char* selected_type, const char* skipped_type) {
    if (!IsPathSafe(dir)) {
        DMOD_LOG_WARN("Invalid directory path (contains unsafe characters): %s\n", dir);
        return;
    }
    
    if (DmfFs_RemoveShadowed(dir, skipped_type, selected_type) != 0) {
        DMOD_LOG_WARN("Failed to remove .%s files from: %s\n", skipped_type, dir);
    }
}

/* One install destination cannot receive two different variants in one run. */
#define MAX_VIEW_SELECTIONS 128
typedef struct { char destination[DMOD_RESOURCE_MAX_PATH_LEN]; char screen[DMOD_SCREEN_MAX_LEN]; } ViewSelection_t;
static ViewSelection_t* g_view_selections = NULL;   /* on the heap: allocated with the first one, freed at the end of the run */
static size_t g_view_selection_count = 0;

static bool RecordViewSelection(const char* destination, const char* screen)
{
    for (size_t i = 0; i < g_view_selection_count; i++) {
        if (strcmp(g_view_selections[i].destination, destination) == 0)
            return strcmp(g_view_selections[i].screen, screen) == 0;
    }
    if (g_view_selection_count == MAX_VIEW_SELECTIONS || strlen(destination) >= sizeof(g_view_selections[0].destination)) return false;
    if (g_view_selections == NULL) {
        g_view_selections = (ViewSelection_t*)Dmod_Malloc(MAX_VIEW_SELECTIONS * sizeof(ViewSelection_t));
        if (g_view_selections == NULL) return false;
    }
    strcpy(g_view_selections[g_view_selection_count].destination, destination);
    strcpy(g_view_selections[g_view_selection_count++].screen, screen);
    return true;
}

/* The big locals of InstallViewDirectory(): on the heap, not on the stack */
typedef struct {
    char staged[1200];
    char backup[1200];
    char prefix[1200];
} InstallviewdirectoryWs_t;
static void InstallviewdirectoryWs_t_Free(InstallviewdirectoryWs_t** ws) { Dmod_Free(*ws); }

/* Stage a complete variant beside its managed destination, then swap it.
 * This removes stale assets after a resolution change without exposing a
 * partially copied view; a failed copy leaves the previous view intact. */
static bool InstallViewDirectory(const char* source, const char* destination)
{
    InstallviewdirectoryWs_t* ws __attribute__((cleanup(InstallviewdirectoryWs_t_Free))) = Dmod_Malloc(sizeof(InstallviewdirectoryWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    if (!IsPathSafe(source) || !IsPathSafe(destination) || !destination[0] ||
        strcmp(destination, "/") == 0 || strcmp(destination, ".") == 0) return false;
    bool exists = DmfFs_Exists(destination);
    if (exists && !DmfFs_IsDir(destination)) return false;
    /* beside the destination: the swap below is a rename, so both stay on one file system */
    if (Dmod_SnPrintf(ws->prefix, sizeof(ws->prefix), "%s.dmf-get", destination) >= (int)sizeof(ws->prefix) ||
        DmfFs_MakeUniqueDir(ws->prefix, ws->staged, sizeof(ws->staged)) != 0) return false;
    bool ok = DmfFs_CopyTree(source, ws->staged) == 0;
    Dmod_SnPrintf(ws->backup, sizeof(ws->backup), "%s.old", ws->staged);
    if (ok && exists) ok = Dmod_Rename(destination, ws->backup) == 0;
    if (ok && Dmod_Rename(ws->staged, destination) != 0) {
        if (exists) Dmod_Rename(ws->backup, destination);
        ok = false;
    }
    DmfFs_RemoveTree(ok && exists ? ws->backup : ws->staged);
    return ok;
}

/* The big locals of ExtractZipAndFindModule(): on the heap, not on the stack */
typedef struct {
    char extract_dir[512];
    char extract_name[256];
    char best_match[512];
    char fallback_match[512];
    char dmd_file[512];
    char dmr_file[512];
    char expected_dmd[256];
    char expected_dmr[256];
    char expected_name[256];
    char expected_dmf[256];
    char expected_dmfc[256];
    char safe_output_dir_1[1024];
    char safe_output_dir_2[1024];
    Dmod_ResourceEntry_t e;
    char source[1024];
    char dest_path[512];
    char metadata_path[512];
    Dmod_ResourceEntry_t res_entry;
    char source_name[DMOD_RESOURCE_MAX_PATH_LEN];
    char full_source[1024];
    char dest_parent[1024];
    char module_dir[1024];
} ExtractzipandfindmoduleWs_t;
static void ExtractzipandfindmoduleWs_t_Free(ExtractzipandfindmoduleWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Extract ZIP file and find DMF/DMFC file
 * 
 * @param zip_path Path to the ZIP file
 * @param output_dir Directory to copy the extracted file to
 * @param module_name Module name to search for
 * @param preferred_type Preferred file type (dmf or dmfc)
 * @param mini_mode If true, only install dmf/dmfc files (ignore other resources from .dmr)
 * @param auto_accept_license If true, automatically accept license without prompting
 * @param output_file Buffer to store the path to the final installed file
 * @param output_file_size Size of output_file buffer
 * @param output_dmd_file Buffer to store the path to the .dmd file if found (can be NULL)
 * @param output_dmd_file_size Size of output_dmd_file buffer
 * @return true if extraction succeeded and DMF/DMFC file was found and copied
 */
static bool ExtractZipAndFindModule(const char* zip_path, const char* output_dir, 
                                     const char* module_name, const char* preferred_type,
                                     bool mini_mode, bool auto_accept_license,
                                     char* output_file, size_t output_file_size,
                                     char* output_dmd_file, size_t output_dmd_file_size, const char* screen) {
    ExtractzipandfindmoduleWs_t* ws __attribute__((cleanup(ExtractzipandfindmoduleWs_t_Free))) = Dmod_Malloc(sizeof(ExtractzipandfindmoduleWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    // Create temporary extraction directory (DMOD_TMP_DIR, TMPDIR or /tmp)
    Dmod_SnPrintf(ws->extract_name, sizeof(ws->extract_name), "dmod_extract_%s", module_name);
    if (DmfFs_MakeTempDir(ws->extract_name, ws->extract_dir, sizeof(ws->extract_dir)) != 0) {
        DMOD_LOG_ERROR("Failed to create a temporary directory in %s\n", DmfFs_TempDir());
        return false;
    }
    
    // Use system unzip command
    
    int result = DmfFs_Unzip(zip_path, ws->extract_dir);
    if (result != 0) {
        DMOD_LOG_ERROR("Failed to extract ZIP file: %s\n", zip_path);
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    DMOD_LOG_INFO("Extracted ZIP to temporary directory\n");
    
    // Search for .dmf or .dmfc files in the extracted directory
    void* dir = Dmod_OpenDir(ws->extract_dir);
    if (!dir) {
        DMOD_LOG_ERROR("Cannot open extracted directory: %s\n", ws->extract_dir);
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    const char* entry_name;
    ws->best_match[0] = '\0';
    ws->fallback_match[0] = '\0';
    ws->dmd_file[0] = '\0';
    ws->dmr_file[0] = '\0';
    int best_priority = 0;
    
    while ((entry_name = Dmod_ReadDir(dir)) != NULL) {
        // Skip . and ..
        if (strcmp(entry_name, ".") == 0 || strcmp(entry_name, "..") == 0) {
            continue;
        }
        
        // Check if it's a .dmf, .dmfc, .dmd or .dmr file
        size_t len = strlen(entry_name);
        bool is_dmf = (len > 4 && strcmp(entry_name + len - 4, ".dmf") == 0);
        bool is_dmfc = (len > 5 && strcmp(entry_name + len - 5, ".dmfc") == 0);
        bool is_dmd = (len > 4 && strcmp(entry_name + len - 4, ".dmd") == 0);
        bool is_dmr = (len > 4 && strcmp(entry_name + len - 4, ".dmr") == 0);
        
        // If it's a .dmd file, check if it matches the module name
        if (is_dmd) {
            Dmod_SnPrintf(ws->expected_dmd, sizeof(ws->expected_dmd), "%s.dmd", module_name);
            if (strcmp(entry_name, ws->expected_dmd) == 0) {
                Dmod_SnPrintf(ws->dmd_file, sizeof(ws->dmd_file), "%s/%s", ws->extract_dir, entry_name);
                DMOD_LOG_INFO("Found dependencies file: %s\n", entry_name);
            }
            continue;
        }
        
        // If it's a .dmr file, check if it matches the module name
        if (is_dmr) {
            Dmod_SnPrintf(ws->expected_dmr, sizeof(ws->expected_dmr), "%s.dmr", module_name);
            if (strcmp(entry_name, ws->expected_dmr) == 0) {
                Dmod_SnPrintf(ws->dmr_file, sizeof(ws->dmr_file), "%s/%s", ws->extract_dir, entry_name);
                DMOD_LOG_INFO("Found resource file: %s\n", entry_name);
            }
            continue;
        }
        
        if (!is_dmf && !is_dmfc) continue;
        
        // Save as fallback if we don't have one yet
        if (ws->fallback_match[0] == '\0') {
            Dmod_SnPrintf(ws->fallback_match, sizeof(ws->fallback_match), "%s/%s", ws->extract_dir, entry_name);
        }
        
        int priority = 0;
        
        // Priority 4: Exact match with module name and preferred type
        if (preferred_type) {
            if ((strcmp(preferred_type, "dmf") == 0 && is_dmf) || 
                (strcmp(preferred_type, "dmfc") == 0 && is_dmfc)) {
                // Check if filename matches module name
                Dmod_SnPrintf(ws->expected_name, sizeof(ws->expected_name), "%s.%s", 
                             module_name, preferred_type);
                if (strcmp(entry_name, ws->expected_name) == 0) {
                    priority = 4;
                }
            }
        }
        
        // Priority 3: Exact match with module name (any type)
        if (priority == 0) {
            Dmod_SnPrintf(ws->expected_dmf, sizeof(ws->expected_dmf), "%s.dmf", module_name);
            Dmod_SnPrintf(ws->expected_dmfc, sizeof(ws->expected_dmfc), "%s.dmfc", module_name);
            if (strcmp(entry_name, ws->expected_dmf) == 0 || strcmp(entry_name, ws->expected_dmfc) == 0) {
                priority = 3;
            }
        }
        
        // Priority 2: Preferred type match
        if (priority == 0 && preferred_type) {
            if ((strcmp(preferred_type, "dmf") == 0 && is_dmf) || 
                (strcmp(preferred_type, "dmfc") == 0 && is_dmfc)) {
                priority = 2;
            }
        }
        
        // Priority 1: Any valid file (already handled as fallback)
        
        if (priority > best_priority) {
            best_priority = priority;
            Dmod_SnPrintf(ws->best_match, sizeof(ws->best_match), "%s/%s", ws->extract_dir, entry_name);
        }
    }
    
    Dmod_CloseDir(dir);
    
    if (ws->dmr_file[0]) {
        GetInstallResourceOutputDir(ws->safe_output_dir_1, sizeof(ws->safe_output_dir_1), output_dir, module_name);
        Dmod_ResourceContext_t* check = InitInstallResourceContext(ws->safe_output_dir_1, module_name);
        bool valid = check && Dmod_Resource_ParseFile(check, ws->dmr_file) &&
                     Dmod_Resource_SelectViews(check, screen);
        if (valid) {
            for (size_t i = 0; i < Dmod_Resource_GetEntryCount(check); i++) {
                Dmod_Resource_GetEntry(check, i, &ws->e);
                if (!ws->e.selected || !ws->e.screen[0] || strcmp(ws->e.key, "views") != 0) continue;     /* (view variants only) */
                Dmod_SnPrintf(ws->source, sizeof(ws->source), "%s/%s", ws->extract_dir, ws->e.source);
                if (!IsPathSafe(ws->source) || !IsPathSafe(ws->e.destination) ||
                    !DmfFs_IsDir(ws->source) ||
                    !RecordViewSelection(ws->e.destination, ws->e.screen)) {
                    DMOD_LOG_ERROR("Invalid, missing or conflicting view variant %s\n", ws->e.screen);
                    valid = false;
                    break;
                }
            }
        }
        if (!valid) {
            DMOD_LOG_ERROR("Cannot select views: %s\n", check && Dmod_Resource_GetError(check) ?
                           Dmod_Resource_GetError(check) : "invalid view resources");
        }
        Dmod_Resource_Free(check);
        if (!valid) {
            DmfFs_RemoveTree(ws->extract_dir);
            return false;
        }
    }

    // Check license acceptance before proceeding
    if (!CheckLicenseAcceptance(ws->extract_dir, module_name, output_dir, auto_accept_license)) {
        DMOD_LOG_INFO("Installation cancelled by user\n");
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    // Use best match or fallback
    const char* selected_temp_file = (ws->best_match[0] != '\0') ? ws->best_match : ws->fallback_match;
    
    if (selected_temp_file[0] == '\0') {
        DMOD_LOG_ERROR("No .dmf or .dmfc file found in ZIP archive\n");
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    // Get just the filename from the selected path
    const char* filename = strrchr(selected_temp_file, '/');
    if (filename) {
        filename++; // Skip the '/'
    } else {
        filename = selected_temp_file;
    }
    
    // Only the selected module file type is installed - the other one (if the
    // package ships both .dmf and .dmfc) is skipped below.
    size_t filename_len = strlen(filename);
    bool selected_is_dmfc = (filename_len > 5 && strcmp(filename + filename_len - 5, ".dmfc") == 0);
    const char* selected_type = selected_is_dmfc ? "dmfc" : "dmf";
    const char* skipped_type  = selected_is_dmfc ? "dmf"  : "dmfc";
    DMOD_LOG_INFO("Selected module file: %s\n", filename);
    
    // Build destination path directly in output_dir
    Dmod_SnPrintf(ws->dest_path, sizeof(ws->dest_path), "%s/%s", output_dir, filename);
    
    // Copy the file to the destination
    result = DmfFs_CopyFile(selected_temp_file, ws->dest_path);
    
    if (result != 0) {
        DMOD_LOG_ERROR("Failed to copy module file to destination\n");
        // Clean up temp directory
        DmfFs_RemoveTree(ws->extract_dir);
        return false;
    }
    
    // Store the final destination path
    strncpy(output_file, ws->dest_path, output_file_size - 1);
    output_file[output_file_size - 1] = '\0';
    
    bool resource_install_failed = false;

    // Retain dependency metadata outside the module directory when requested.
    // Also retain .dmr so later configuration copying can resolve custom mappings.
    const char* metadata_sources[] = {ws->dmd_file, g_package_dir ? ws->dmr_file : ""};
    const char* metadata_dir = g_package_dir ? g_package_dir : output_dir;
    for (size_t i = 0; i < 2; i++) {
        const char* source = metadata_sources[i];
        if (source[0] == '\0' ||
            (i == 0 && (output_dmd_file == NULL || output_dmd_file_size == 0))) {
            continue;
        }
        const char* metadata_name = strrchr(source, '/');
        metadata_name = metadata_name ? metadata_name + 1 : source;
        int path_len = Dmod_SnPrintf(ws->metadata_path, sizeof(ws->metadata_path), "%s/%s",
                                    metadata_dir, metadata_name);
        if (path_len < 0 || (size_t)path_len >= sizeof(ws->metadata_path)) {
            DMOD_LOG_ERROR("Metadata destination is too long\n");
            resource_install_failed = true;
            continue;
        }
        if (g_package_dir && DmfFs_Exists(ws->metadata_path) && !DmfFs_IsFile(ws->metadata_path)) {
            DMOD_LOG_ERROR("Metadata destination is not a regular file: %s\n", ws->metadata_path);
            resource_install_failed = true;
            continue;
        }
        if (DmfFs_CopyFile(source, ws->metadata_path) != 0) {
            DMOD_LOG_ERROR("Failed to copy metadata to: %s\n", ws->metadata_path);
            if (g_package_dir) resource_install_failed = true;
        } else if (i == 0) {
            Dmod_SnPrintf(output_dmd_file, output_dmd_file_size, "%s", ws->metadata_path);
            DMOD_LOG_INFO("Dependencies file copied to: %s\n", output_dmd_file);
        }
    }

    // Process .dmr file if found
    if (ws->dmr_file[0] != '\0') {
        DMOD_LOG_INFO("Processing resource file: %s\n", ws->dmr_file);

        // Resolve non-module resources relative to the optional package root.
        GetInstallResourceOutputDir(ws->safe_output_dir_2, sizeof(ws->safe_output_dir_2), output_dir, module_name);
        Dmod_ResourceContext_t* res_ctx = InitInstallResourceContext(ws->safe_output_dir_2, module_name);
        if (!res_ctx) {
            DMOD_LOG_ERROR("Failed to initialize resource parser\n");
            if (g_package_dir) resource_install_failed = true;
        } else {
            // Parse the .dmr file
            if (!Dmod_Resource_ParseFile(res_ctx, ws->dmr_file)) {
                DMOD_LOG_ERROR("Failed to parse resource file: %s\n", 
                        Dmod_Resource_GetError(res_ctx));
                if (g_package_dir) resource_install_failed = true;
                Dmod_Resource_Free(res_ctx);
            } else {
                Dmod_Resource_SelectViews(res_ctx, screen);
                Dmod_Resource_SelectIcons(res_ctx, screen);
                size_t res_count = Dmod_Resource_GetEntryCount(res_ctx);
                DMOD_LOG_INFO("Found %zu resource entries in .dmr file\n", res_count);
                
                // Install resources based on mini_mode
                for (size_t i = 0; i < res_count; i++) {
                    if (!Dmod_Resource_GetEntry(res_ctx, i, &ws->res_entry)) {
                        DMOD_LOG_ERROR("Failed to get resource entry %zu\n", i);
                        if (g_package_dir) resource_install_failed = true;
                        continue;
                    }
                    
                    if (!ws->res_entry.selected) continue;
                    bool is_views = strcmp(ws->res_entry.key, "views") == 0;
                    bool is_icon = strcmp(ws->res_entry.key, "icon") == 0;

                    bool redirect_license = g_license_dir && strcmp(ws->res_entry.key, "license") == 0;

                    // Keep runtime views, the icons and explicitly requested licenses in mini mode.
                    if (mini_mode && !ws->res_entry.is_dmf_dmfc && !is_views && !is_icon && !redirect_license) {
                        DMOD_LOG_INFO("  Skipping resource '%s' (mini mode)\n", ws->res_entry.key);
                        continue;
                    }
                    
                    // Install only the selected module file type (dmf or dmfc)
                    if (ws->res_entry.is_dmf_dmfc && strcmp(ws->res_entry.key, selected_type) != 0) {
                        DMOD_LOG_INFO("  Skipping resource '%s' (installing %s only)\n", 
                               ws->res_entry.key, selected_type);
                        continue;
                    }
                    
                    if (g_package_dir && ws->res_entry.is_dmf_dmfc) {
                        // Keep binary resources flat in the module output directory,
                        // regardless of their package-relative .dmr destination.
                        const char* binary_name = strrchr(ws->res_entry.source, '/');
                        binary_name = binary_name ? binary_name + 1 : ws->res_entry.source;
                        int path_len = Dmod_SnPrintf(ws->res_entry.destination, sizeof(ws->res_entry.destination),
                                                    "%s/%s", output_dir, binary_name);
                        size_t name_len = strlen(binary_name);
                        const char* suffix = strcmp(ws->res_entry.key, "dmfc") == 0 ? ".dmfc" : ".dmf";
                        size_t suffix_len = strlen(suffix);
                        if (path_len < 0 || (size_t)path_len >= sizeof(ws->res_entry.destination) ||
                            name_len <= suffix_len || strcmp(binary_name + name_len - suffix_len, suffix) != 0) {
                            DMOD_LOG_ERROR("Invalid module resource destination\n");
                            resource_install_failed = true;
                            continue;
                        }
                    }

                    if (redirect_license) {
                        // Keep each module's licenses separate and preserve source names.
                        // Strip trailing slashes so directory resources also have a basename.
                        Dmod_SnPrintf(ws->source_name, sizeof(ws->source_name), "%s", ws->res_entry.source);
                        size_t source_len = strlen(ws->source_name);
                        while (source_len > 0 && ws->source_name[source_len - 1] == '/') {
                            ws->source_name[--source_len] = '\0';
                        }
                        const char* basename = strrchr(ws->source_name, '/');
                        basename = basename ? basename + 1 : ws->source_name;
                        int path_len = Dmod_SnPrintf(ws->res_entry.destination, sizeof(ws->res_entry.destination),
                                                    "%s/%s/%s", g_license_dir, module_name, basename);
                        if (basename[0] == '\0' || strcmp(basename, ".") == 0 ||
                            strcmp(basename, "..") == 0 || path_len < 0 ||
                            (size_t)path_len >= sizeof(ws->res_entry.destination)) {
                            DMOD_LOG_ERROR("  Invalid or too long license destination\n");
                            resource_install_failed = true;
                            continue;
                        }
                    }

                    DMOD_LOG_INFO("  Installing resource '%s': %s => %s\n", 
                           ws->res_entry.key, ws->res_entry.source, ws->res_entry.destination);
                    
                    // Build source path (relative to extract_dir)
                    Dmod_SnPrintf(ws->full_source, sizeof(ws->full_source), "%s/%s", 
                                 ws->extract_dir, ws->res_entry.source);
                    
                    // Validate paths for safety
                    if (!IsPathSafe(ws->full_source) || !IsPathSafe(ws->res_entry.destination)) {
                        DMOD_LOG_ERROR("  Invalid path detected (contains unsafe characters)\n");
                        if (redirect_license || g_package_dir) resource_install_failed = true;
                        continue;
                    }
                    
                    // Check if source is a file or directory
                    bool source_is_dir = DmfFs_IsDir(ws->full_source);
                    if (!source_is_dir && !DmfFs_IsFile(ws->full_source)) {
                        DMOD_LOG_WARN("  Resource source not found: %s\n", ws->full_source);
                        // Packages can declare optional resources (e.g. docs) that
                        // are absent from a release. Keep skipping those as before.
                        if (redirect_license || (g_package_dir && ws->res_entry.is_dmf_dmfc)) {
                            resource_install_failed = true;
                        }
                        continue;
                    }
                    
                    if (g_package_dir && ws->res_entry.is_dmf_dmfc && source_is_dir) {
                        DMOD_LOG_ERROR("Module resource must be a regular file: %s\n", ws->full_source);
                        resource_install_failed = true;
                        continue;
                    }

                    // Create destination directory if needed
                    strncpy(ws->dest_parent, ws->res_entry.destination, sizeof(ws->dest_parent) - 1);
                    ws->dest_parent[sizeof(ws->dest_parent) - 1] = '\0';
                    
                    char* last_slash = strrchr(ws->dest_parent, '/');
                    if (last_slash) {
                        *last_slash = '\0';
                        
                        // Validate parent path
                        if (!IsPathSafe(ws->dest_parent)) {
                            DMOD_LOG_ERROR("  Invalid destination path (contains unsafe characters)\n");
                            if (redirect_license || g_package_dir) resource_install_failed = true;
                            continue;
                        }
                        
                        int mkdir_result = DmfFs_MakeDirs(ws->dest_parent);
                        if (mkdir_result != 0) {
                            DMOD_LOG_ERROR("  Failed to create destination directory: %s\n", ws->dest_parent);
                            if (redirect_license || g_package_dir) resource_install_failed = true;
                            continue;
                        }
                    }
                    
                    if (is_views && ws->res_entry.screen[0]) {
                        if (!InstallViewDirectory(ws->full_source, ws->res_entry.destination)) {
                            resource_install_failed = true;
                        }
                        continue;
                    }

                    // Copy the resource
                    int cp_result;
                    if (source_is_dir && (is_views || redirect_license || g_package_dir)) {
                        // Copy directory contents so repeated installs do not nest them.
                        cp_result = DmfFs_CopyTree(ws->full_source, ws->res_entry.destination);
                    } else if (source_is_dir) {
                        cp_result = DmfFs_CopyDir(ws->full_source, ws->res_entry.destination);
                    } else {
                        cp_result = DmfFs_CopyFile(ws->full_source, ws->res_entry.destination);
                    }
                    if (cp_result == 0) {
                        DMOD_LOG_INFO("  Resource installed successfully\n");
                    } else {
                        DMOD_LOG_ERROR("  Failed to install resource\n");
                        if (redirect_license || g_package_dir) resource_install_failed = true;
                    }
                }
                
                Dmod_Resource_Free(res_ctx);
            }
        }
    } else {
        // No .dmr file found - copy the package under the selected resource root.
        // This ensures config files and other resources are available
        DMOD_LOG_INFO("No .dmr file found, copying entire package structure\n");
        
        int module_dir_len = Dmod_SnPrintf(ws->module_dir, sizeof(ws->module_dir), "%s/%s",
                                           g_package_dir ? g_package_dir : output_dir, module_name);
        
        // Validate path for safety
        if (module_dir_len >= 0 && (size_t)module_dir_len < sizeof(ws->module_dir) && IsPathSafe(ws->module_dir)) {
            // Create module directory
            int mkdir_result = DmfFs_MakeDirs(ws->module_dir);
            
            if (mkdir_result == 0) {
                // Copy all contents from extract_dir to module_dir
                int cp_result = DmfFs_CopyTree(ws->extract_dir, ws->module_dir);
                
                if (cp_result == 0) {
                    // Drop module files of the non-selected type (dmf or dmfc)
                    RemoveSkippedModuleFiles(ws->module_dir, selected_type, skipped_type);
                    DMOD_LOG_INFO("Package contents copied to: %s\n", ws->module_dir);
                } else {
                    DMOD_LOG_WARN("Failed to copy package contents to module directory\n");
                    if (g_package_dir) resource_install_failed = true;
                }
            } else {
                DMOD_LOG_WARN("Failed to create module directory: %s\n", ws->module_dir);
                if (g_package_dir) resource_install_failed = true;
            }
        } else if (g_package_dir) {
            DMOD_LOG_ERROR("Invalid package directory\n");
            resource_install_failed = true;
        }
    }
    
    // Clean up: remove ZIP file and temp directory
    DmfFs_RemoveFile(zip_path);
    
    DmfFs_RemoveTree(ws->extract_dir);
    
    if (resource_install_failed) {
        return false;
    }
    DMOD_LOG_INFO("Module installed to: %s\n", output_file);
    return true;
}

/* The big locals of ProcessModuleDependencies(): on the heap, not on the stack */
typedef struct {
    Dmod_DependencyEntry_t dep_entry;
} ProcessmoduledependenciesWs_t;
static void ProcessmoduledependenciesWs_t_Free(ProcessmoduledependenciesWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Process and download dependencies for a module
 * 
 * @param module_file_path Path to the DMF/DMFC file
 * @param dmd_file_path Path to the .dmd file (can be NULL)
 * @param output_dir Output directory for dependencies
 * @param tools_name Tools name for substitution
 * @param arch_name Architecture name for substitution
 * @param cpu_name CPU name for substitution (can be NULL)
 * @param cpu_family CPU family for substitution (can be NULL)
 * @param preferred_type Preferred file type
 * @param default_manifest Default manifest URL
 * @param ignore_missing Whether to ignore missing dependencies
 * @param auto_accept_license If true, automatically accept license without prompting
 * @return 0 on success, non-zero on failure
 */
static int ProcessModuleDependencies(const char* module_file_path, const char* dmd_file_path,
                                      const char* output_dir, const char* tools_name,
                                      const char* arch_name, const char* cpu_name,
                                      const char* cpu_family, const char* preferred_type,
                                      const char* default_manifest, bool ignore_missing,
                                      bool skip_dmod_ver_check, bool mini_mode,
                                      bool auto_accept_license,
                                      InstallationCounts_t* counts, const char* screen) {
    ProcessmoduledependenciesWs_t* ws __attribute__((cleanup(ProcessmoduledependenciesWs_t_Free))) = Dmod_Malloc(sizeof(ProcessmoduledependenciesWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return 1;
    }
    int failed_count = 0;
    
    // First, try to load dependencies from .dmd file if provided
    if (dmd_file_path != NULL && Dmod_Access(dmd_file_path, DMOD_R_OK) == 0) {
        DMOD_LOG_INFO("Processing dependencies from: %s\n", dmd_file_path);
        
        // Initialize dependencies parser
        Dmod_DependenciesContext_t* dep_ctx = Dmod_Dependencies_Init(default_manifest, DownloadWithCurl, NULL);
        if (!dep_ctx) {
            DMOD_LOG_ERROR("Failed to initialize dependencies parser\n");
            return 1;
        }
        
        // Parse the .dmd file
        if (!Dmod_Dependencies_ParseFile(dep_ctx, dmd_file_path)) {
            DMOD_LOG_ERROR("Failed to parse dependencies file: %s\n", 
                    Dmod_Dependencies_GetError(dep_ctx));
            Dmod_Dependencies_Free(dep_ctx);
            return 1;
        }
        
        size_t dep_count = Dmod_Dependencies_GetEntryCount(dep_ctx);
        DMOD_LOG_INFO("Found %zu dependencies in .dmd file\n", dep_count);
        
        // Shared public-manifest fallback context: lazily initialised on first miss,
        // then reused for subsequent entries so each module is always tried against its
        // own primary manifest first and the public manifest second.
        Dmod_ManifestContext_t* dep_fallback_ctx = NULL;

        // Download each dependency
        for (size_t i = 0; i < dep_count; i++) {
            if (!Dmod_Dependencies_GetEntry(dep_ctx, i, &ws->dep_entry)) {
                DMOD_LOG_ERROR("Failed to get dependency entry %zu\n", i);
                failed_count++;
                continue;
            }
            
            DMOD_LOG_INFO("  [%zu/%zu] %s%s%s%s\n", 
                   i + 1, dep_count,
                   ws->dep_entry.name,
                   ws->dep_entry.version[0] ? "@" : "",
                   ws->dep_entry.version[0] ? ws->dep_entry.version : "",
                   ws->dep_entry.builtin ? " @builtin" : "");

            if (ws->dep_entry.builtin && !g_builtin_dir) {
                InstallBuiltin(&ws->dep_entry, NULL, tools_name, arch_name, cpu_name, cpu_family, counts);
                continue;
            }
            
            // Initialize manifest parser for this dependency
            Dmod_ManifestContext_t* man_ctx = Dmod_Manifest_Init(tools_name, arch_name, cpu_name, cpu_family, DownloadWithCurl, NULL);
            if (!man_ctx) {
                DMOD_LOG_ERROR("    Failed to initialize manifest parser\n");
                failed_count++;
                continue;
            }
            
            // Parse manifest
            bool man_parse_success = false;
            if (strncmp(ws->dep_entry.manifest, "http://", 7) == 0 || 
                strncmp(ws->dep_entry.manifest, "https://", 8) == 0) {
                man_parse_success = Dmod_Manifest_ParseUrl(man_ctx, ws->dep_entry.manifest);
            } else {
                man_parse_success = Dmod_Manifest_ParseFile(man_ctx, ws->dep_entry.manifest);
            }
            
            if (!man_parse_success) {
                DMOD_LOG_ERROR("    Failed to parse manifest: %s\n", 
                        Dmod_Manifest_GetError(man_ctx));
                Dmod_Manifest_Free(man_ctx);
                failed_count++;
                continue;
            }

            // Select context: try primary manifest first; fall back to public manifest if needed.
            // dep_fallback_ctx is shared across loop iterations – parsed only once.
            Dmod_ManifestContext_t* active_ctx = GetContextForModule(
                man_ctx, &dep_fallback_ctx, ws->dep_entry.manifest, ws->dep_entry.name,
                ws->dep_entry.version[0] ? ws->dep_entry.version : NULL,
                tools_name, arch_name, cpu_name, cpu_family, false);
            if (!active_ctx) {
                Dmod_Manifest_Free(man_ctx);
                failed_count++;
                continue;
            }

            if (ws->dep_entry.builtin) {
                if (InstallBuiltin(&ws->dep_entry, active_ctx, tools_name, arch_name, cpu_name, cpu_family, counts) != 0) {
                    failed_count++;
                }
                Dmod_Manifest_Free(man_ctx);
                continue;
            }
            
            // Download the dependency (with its own dependencies)
            int download_result = DownloadModule(
                ws->dep_entry.name,
                ws->dep_entry.version[0] ? ws->dep_entry.version : NULL,
                active_ctx,
                output_dir,
                tools_name,
                arch_name,
                cpu_name,
                cpu_family,
                preferred_type,
                true,  // download dependencies recursively
                default_manifest,
                ignore_missing,
                skip_dmod_ver_check,
                mini_mode,
                auto_accept_license,
                counts,
                ws->dep_entry.screen[0] ? ws->dep_entry.screen : screen
            );
            
            Dmod_Manifest_Free(man_ctx);
            
            if (download_result != 0) {
                failed_count++;
            }
        }

        if (dep_fallback_ctx) Dmod_Manifest_Free(dep_fallback_ctx);
        
        Dmod_Dependencies_Free(dep_ctx);
    }
    // If no .dmd file, try to extract dependencies from the module itself
    else if (module_file_path != NULL) {
        DMOD_LOG_INFO("No .dmd file found, checking module for dependencies\n");
        
#if DMOD_SYSTEM_EN == ON
        // Initialize Dmod system if not already initialized (the tool is the system; a module runs inside one)
        static bool dmod_initialized = false;
        if (!dmod_initialized) {
            if (!Dmod_Initialize(0, 0)) {
                DMOD_LOG_ERROR("Failed to initialize Dmod system\n");
                return 1;
            }
            dmod_initialized = true;
        }
        
        // Enable crossplatform mode as required
        Dmod_SetCrossplatformMode(true);
#endif
        
        // Try to read dependencies from the module file
        Dmod_RequiredModule_t required_modules[DMOD_MAX_REQUIRED_MODULES];
        memset(required_modules, 0, sizeof(required_modules));
        
        if (Dmod_ReadRequiredModules(module_file_path, required_modules, DMOD_MAX_REQUIRED_MODULES)) {
            DMOD_LOG_INFO("Reading dependencies from module file\n");
            
            // Count non-system dependencies
            int dep_count = 0;
            for (size_t i = 0; i < DMOD_MAX_REQUIRED_MODULES; i++) {
                if (required_modules[i].Name[0] != '\0' && !required_modules[i].SystemModule) {
                    dep_count++;
                }
            }
            
            if (dep_count > 0) {
                DMOD_LOG_INFO("Found %d non-system dependencies in module\n", dep_count);
                
                // Shared public-manifest fallback context: lazily initialised on first miss,
                // then reused for subsequent entries so each module is always tried against its
                // own primary manifest first and the public manifest second.
                Dmod_ManifestContext_t* bin_fallback_ctx = NULL;

                // Download each dependency
                int processed = 0;
                for (size_t i = 0; i < DMOD_MAX_REQUIRED_MODULES; i++) {
                    if (required_modules[i].Name[0] == '\0') continue;
                    if (required_modules[i].SystemModule) {
                        DMOD_LOG_INFO("  Skipping system module: %s\n", required_modules[i].Name);
                        continue;
                    }
                    
                    processed++;
                    DMOD_LOG_INFO("  [%d/%d] %s%s%s\n", 
                           processed, dep_count,
                           required_modules[i].Name,
                           required_modules[i].Version[0] ? "@" : "",
                           required_modules[i].Version[0] ? required_modules[i].Version : "");
                    
                    // Initialize manifest parser
                    Dmod_ManifestContext_t* man_ctx = Dmod_Manifest_Init(tools_name, arch_name, cpu_name, cpu_family, DownloadWithCurl, NULL);
                    if (!man_ctx) {
                        DMOD_LOG_ERROR("    Failed to initialize manifest parser\n");
                        failed_count++;
                        continue;
                    }
                    
                    // Parse default manifest
                    bool man_parse_success = false;
                    if (strncmp(default_manifest, "http://", 7) == 0 || 
                        strncmp(default_manifest, "https://", 8) == 0) {
                        man_parse_success = Dmod_Manifest_ParseUrl(man_ctx, default_manifest);
                    } else {
                        man_parse_success = Dmod_Manifest_ParseFile(man_ctx, default_manifest);
                    }
                    
                    if (!man_parse_success) {
                        DMOD_LOG_ERROR("    Failed to parse manifest: %s\n", 
                                Dmod_Manifest_GetError(man_ctx));
                        Dmod_Manifest_Free(man_ctx);
                        failed_count++;
                        continue;
                    }

                    // Select context: try primary manifest first; fall back to public manifest if needed.
                    // bin_fallback_ctx is shared across loop iterations – parsed only once.
                    Dmod_ManifestContext_t* active_ctx = GetContextForModule(
                        man_ctx, &bin_fallback_ctx, default_manifest, required_modules[i].Name,
                        required_modules[i].Version[0] ? required_modules[i].Version : NULL,
                        tools_name, arch_name, cpu_name, cpu_family, false);
                    if (!active_ctx) {
                        Dmod_Manifest_Free(man_ctx);
                        failed_count++;
                        continue;
                    }
                    
                    // Download the dependency (with its own dependencies)
                    int download_result = DownloadModule(
                        required_modules[i].Name,
                        required_modules[i].Version[0] ? required_modules[i].Version : NULL,
                        active_ctx,
                        output_dir,
                        tools_name,
                        arch_name,
                        cpu_name,
                        cpu_family,
                        preferred_type,
                        true,  // download dependencies recursively
                        default_manifest,
                        ignore_missing,
                        skip_dmod_ver_check,
                        mini_mode,
                        auto_accept_license,
                        counts,
                        screen
                    );
                    
                    Dmod_Manifest_Free(man_ctx);
                    
                    if (download_result != 0) {
                        failed_count++;
                    }
                }

                if (bin_fallback_ctx) Dmod_Manifest_Free(bin_fallback_ctx);
            } else {
                DMOD_LOG_INFO("No non-system dependencies found in module\n");
            }
        } else {
            DMOD_LOG_INFO("Could not read dependencies from module (may not have any)\n");
        }
    }
    
    return failed_count;
}

/**
 * @brief Get environment variable or default value
 */
static const char* GetEnvOrDefault(const char* env_name, const char* default_value) {
    const char* value = Dmod_GetEnv(env_name);
    return value ? value : default_value;
}

/**
 * @brief Create directory if it doesn't exist
 */
static bool EnsureDirectory(const char* path) {
    // Check if directory exists by trying to access it
    if (Dmod_Access(path, DMOD_F_OK) == 0) {
        return true;  // Directory already exists
    }
    
    // Create directory
    if (Dmod_MakeDir(path, 0755) != 0) {
        DMOD_LOG_ERROR("Failed to create directory: %s\n", path);
        return false;
    }
    
    return true;
}

/* The big locals of GetContextForModule(): on the heap, not on the stack */
typedef struct {
    Dmod_ManifestEntry_t probe_entry;
} GetcontextformoduleWs_t;
static void GetcontextformoduleWs_t_Free(GetcontextformoduleWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Return the manifest context to use for a given module, with fallback to the public manifest.
 *
 * Tries primary_ctx first. If the module is not found in primary_ctx and fallback is allowed,
 * the public manifest is lazily initialised into *fallback_ctx (only once) and returned.
 * primary_ctx is never freed by this function – both contexts remain alive so that subsequent
 * module lookups still use primary_ctx as the first choice.
 *
 * @param primary_ctx       Primary (provided) manifest context.
 * @param fallback_ctx      Pointer to the lazily-initialised public-manifest context.
 *                          Must point to NULL on first call; updated in-place on first fallback.
 * @param primary_path      Path/URL of primary_ctx (to detect if already the public manifest).
 * @param module_name       Module name to probe.
 * @param module_version    Module version to probe (NULL or empty for any version).
 * @param tools_name        Tools name for initialising the fallback context.
 * @param arch_name         Architecture name for initialising the fallback context.
 * @param cpu_name          CPU name (can be NULL).
 * @param cpu_family        CPU family (can be NULL).
 * @param no_fallback       When true, always return primary_ctx without probing the public manifest.
 * @return The context to use for the module (primary_ctx or *fallback_ctx), or NULL on error.
 */
static Dmod_ManifestContext_t* GetContextForModule(
    Dmod_ManifestContext_t* primary_ctx,
    Dmod_ManifestContext_t** fallback_ctx,
    const char* primary_path,
    const char* module_name,
    const char* module_version,
    const char* tools_name,
    const char* arch_name,
    const char* cpu_name,
    const char* cpu_family,
    bool no_fallback)
{
    GetcontextformoduleWs_t* ws __attribute__((cleanup(GetcontextformoduleWs_t_Free))) = Dmod_Malloc(sizeof(GetcontextformoduleWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return NULL;
    }
    /* If the caller disabled fallback, or the provided manifest IS the public one,
       always use the primary context without any probing. */
    if (no_fallback || strcmp(primary_path, DEFAULT_MANIFEST_URL) == 0) {
        return primary_ctx;
    }

    /* Check if the module exists in the primary manifest. */
    if (Dmod_Manifest_FindEntry(primary_ctx, module_name,
                                (module_version && module_version[0]) ? module_version : NULL,
                                NULL, &ws->probe_entry)) {
        return primary_ctx;  /* Found – use provided manifest */
    }

    /* Module not in primary manifest – initialise the public fallback if needed. */
    DMOD_LOG_INFO("Module '%s' not found in provided manifest, trying public manifest: %s\n",
                  module_name, DEFAULT_MANIFEST_URL);

    if (*fallback_ctx == NULL) {
        *fallback_ctx = Dmod_Manifest_Init(tools_name, arch_name, cpu_name, cpu_family, DownloadWithCurl, NULL);
        if (!*fallback_ctx) {
            DMOD_LOG_ERROR("Error: Failed to initialize manifest parser for public manifest\n");
            return NULL;
        }
        if (!Dmod_Manifest_ParseUrl(*fallback_ctx, DEFAULT_MANIFEST_URL)) {
            DMOD_LOG_ERROR("Error: Failed to parse public manifest: %s\n",
                           Dmod_Manifest_GetError(*fallback_ctx));
            Dmod_Manifest_Free(*fallback_ctx);
            *fallback_ctx = NULL;
            return NULL;
        }
        DMOD_LOG_INFO("Public manifest loaded with %zu entries\n", Dmod_Manifest_GetEntryCount(*fallback_ctx));
    }

    return *fallback_ctx;
}

/* The big locals of FindManifest(): on the heap, not on the stack */
typedef struct {
    char path[512];
} FindmanifestWs_t;
static void FindmanifestWs_t_Free(FindmanifestWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Find manifest file in default locations
 */
static char* FindManifest(const char* dmf_dir, const char* dmfc_dir) {
    FindmanifestWs_t* ws __attribute__((cleanup(FindmanifestWs_t_Free))) = Dmod_Malloc(sizeof(FindmanifestWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return NULL;
    }
    
    // Check dmf directory
    Dmod_SnPrintf(ws->path, sizeof(ws->path), "%s/%s", dmf_dir, DEFAULT_MANIFEST);
    if (Dmod_Access(ws->path, DMOD_R_OK) == 0) {
        size_t len = strlen(ws->path);
        char* result = Dmod_Malloc(len + 1);
        if (result) strcpy(result, ws->path);
        return result;
    }
    
    // Check dmfc directory
    Dmod_SnPrintf(ws->path, sizeof(ws->path), "%s/%s", dmfc_dir, DEFAULT_MANIFEST);
    if (Dmod_Access(ws->path, DMOD_R_OK) == 0) {
        size_t len = strlen(ws->path);
        char* result = Dmod_Malloc(len + 1);
        if (result) strcpy(result, ws->path);
        return result;
    }
    
    // Note: We no longer check the current directory for manifest.dmm
    // as this behavior was annoying and unexpected
    
    return NULL;
}

/**
 * @brief Print usage information
 */
static void PrintUsage(const char* app_name) {
    Dmod_Printf("Usage: %s [options] <command> [<module_name>[@version]]\n\n", app_name);
    Dmod_Printf("Commands:\n");
    Dmod_Printf("  install <module>          Download and install module (default command)\n");
    Dmod_Printf("  headers <module>          Extract module headers to output directory\n");
    Dmod_Printf("  docs <module>             Extract module documentation to output directory\n");
    Dmod_Printf("  icon <module>             Extract the icons of the module (the screen's own, else the default) to the\n");
    Dmod_Printf("                            icons directory (-o, --icons-dir, $DMOD_ICONS_DIR, otherwise $DMOD_DMF_DIR/icons)\n");
    Dmod_Printf("  lib <module>              Extract module static library to output directory\n");
    Dmod_Printf("  builtin <module> | -d <path>\n");
    Dmod_Printf("                            Install only the libraries of the system (@builtin entries) that the module(s)\n");
    Dmod_Printf("                            and their dependencies need, to the output directory (default: $DMOD_BUILTIN_DIR,\n");
    Dmod_Printf("                            otherwise $DMOD_DMF_DIR/builtin); they are listed in <output>/builtin.dmd\n\n");
    Dmod_Printf("Options:\n");
    Dmod_Printf("  -d, --dependencies <path> Path or URL to dependencies (.dmd) file\n");
    Dmod_Printf("  -m, --manifest <path>     Path or URL to manifest file\n");
    Dmod_Printf("  -o, --output-dir <path>   Output directory for downloaded modules\n");
    Dmod_Printf("  --config-dir <path>       Directory where configuration files should be copied\n");
    Dmod_Printf("  --config <path>           Configuration file to copy (for single module only)\n");
    Dmod_Printf("  --config-dest <name>      Custom destination filename for config file\n");
    Dmod_Printf("  --config-map <map>        Route tagged configs to different directories (with -d), e.g.\n");
    Dmod_Printf("                            \"driver:./config/drivers;service:./config/services\"\n");
    Dmod_Printf("  --screen <ID>             Select runtime view resources (default: $DMOD_SCREEN)\n");
    Dmod_Printf("  --views-dir <path>        Directory where views of the installed applications are placed,\n");
    Dmod_Printf("                            each module in its own <path>/<module> (= ${views_dir} in .dmr)\n");
    Dmod_Printf("                            (default: $DMOD_VIEWS_DIR, otherwise <package-dir>/views or <output-dir>/views)\n");
    Dmod_Printf("  --icons-dir <path>        Directory of the icons of the installed modules: <path>/<module>.dmvi, an icon variant\n");
    Dmod_Printf("                            (a size) in <path>/<variant>/<module>.dmvi (= ${icons_dir} in .dmr)\n");
    Dmod_Printf("                            (default: $DMOD_ICONS_DIR, otherwise <package-dir>/icons or <output-dir>/icons)\n");
    Dmod_Printf("  --package-dir <path>      Root for unpacked package resources and .dmd/.dmr metadata\n");
    Dmod_Printf("                            (default: $DMOD_PACKAGE_DIR, otherwise the module output directory)\n");
    Dmod_Printf("  --license-dir <path>      Install .dmr license resources to <path>/<module>/<source-name>\n");
    Dmod_Printf("                            (default: $DMOD_LICENSE_DIR, otherwise the .dmr destination)\n");
    Dmod_Printf("                            Also installs licenses in --mini mode\n");
    Dmod_Printf("  --builtin-dir <path>      Install the libraries of the system (@builtin entries) to <path>/<module>/lib and\n");
    Dmod_Printf("                            <path>/<module>/include and list them in <path>/builtin.dmd\n");
    Dmod_Printf("                            (default: $DMOD_BUILTIN_DIR; without it they are not installed)\n");
    Dmod_Printf("  -D, --define <VAR=value>  Define variable for config path substitution\n");
    Dmod_Printf("  -t, --tools-name <name>   Tools name for variable substitution\n");
    Dmod_Printf("  -a, --arch-name <name>    Architecture name for variable substitution\n");
    Dmod_Printf("  --cpu-name <name>         CPU name for variable substitution (e.g., stm32f746ngh6)\n");
    Dmod_Printf("  --cpu-family <name>       CPU family for variable substitution (e.g., stm32f7)\n");
    Dmod_Printf("  --type <dmf|dmfc>         Prefer dmf or dmfc file type (default: dmfc)\n");
    Dmod_Printf("  --no-dependencies         Don't download dependencies\n");
    Dmod_Printf("  --ignore-missing          Ignore missing dependencies and continue\n");
    Dmod_Printf("  --skip-arch-check         Skip architecture compatibility check\n");
    Dmod_Printf("  --skip-dmod-ver-check     Skip DMOD version compatibility check\n");
    Dmod_Printf("  --mini                    Install module files, views and explicitly requested licenses\n");
    Dmod_Printf("  --no-fallback             Don't fall back to public manifest if module not found in provided manifest\n");
    Dmod_Printf("  --auth-header <spec>      Send an HTTP header with the requests to a private registry;\n");
    Dmod_Printf("                            <spec> = \"<http(s) url prefix> <Name: value>\", e.g.\n");
    Dmod_Printf("                            \"http://192.168.0.5:3000 Authorization: token <token>\".\n");
    Dmod_Printf("                            Only URLs starting with the prefix get the header\n");
    Dmod_Printf("                            (prefer the environment variable: arguments are visible in ps)\n");
    Dmod_Printf("  -y, --yes                 Automatic yes to license prompts (non-interactive mode)\n");
    Dmod_Printf("  -c, --clear-cache         Clear downloaded manifests and packages cache\n");
    Dmod_Printf("  -h, --help                Show this help message\n");
    Dmod_Printf("  -v, --version             Show version information\n\n");
    Dmod_Printf("Environment Variables:\n");
    Dmod_Printf("  %s       Tools name (e.g., arch/x86_64)\n", ENV_TOOLS_NAME);
    Dmod_Printf("  %s          DMF output directory\n", ENV_DMF_DIR);
    Dmod_Printf("  %s         DMFC output directory\n", ENV_DMFC_DIR);
    Dmod_Printf("  %s      Default manifest path or URL\n", ENV_MANIFEST);
    Dmod_Printf("  %s       Include/headers output directory\n", ENV_INC_DIR);
    Dmod_Printf("  %s       Documentation output directory\n", ENV_DOC_DIR);
    Dmod_Printf("  %s       Static library output directory\n", ENV_LIB_DIR);
    Dmod_Printf("  %s     Views output directory (same as --views-dir)\n", ENV_VIEWS_DIR);
    Dmod_Printf("  %s     Icons output directory (same as --icons-dir)\n", ENV_ICONS_DIR);
    Dmod_Printf("  %s   License output directory (same as --license-dir)\n", ENV_LICENSE_DIR);
    Dmod_Printf("  %s   Package resource directory (same as --package-dir)\n", ENV_PACKAGE_DIR);
    Dmod_Printf("  %s   Libraries of the system directory (same as --builtin-dir)\n", ENV_BUILTIN_DIR);
    Dmod_Printf("  %s      Cache directory (default: ~/.cache/dmod/dmf-get)\n", ENV_CACHE_DIR);
    Dmod_Printf("  %s   Same as --auth-header\n\n", ENV_AUTH_HEADER);
    Dmod_Printf("Examples:\n");
    Dmod_Printf("  %s mymodule              # Download latest version\n", app_name);
    Dmod_Printf("  %s install mymodule      # Same as above (install is explicit)\n", app_name);
    Dmod_Printf("  %s headers dmini -o ./dmini/inc  # Extract headers to specified path\n", app_name);
    Dmod_Printf("  %s headers dmini         # Extract headers to $DMOD_INC_DIR or $DMOD_DMF_DIR/dmini/inc\n", app_name);
    Dmod_Printf("  %s docs dmini -o ./dmini/docs    # Extract docs to specified path\n", app_name);
    Dmod_Printf("  %s docs dmini            # Extract docs to $DMOD_DOC_DIR or $DMOD_DMF_DIR/dmini/docs\n", app_name);
    Dmod_Printf("  %s icon dmell -o ./icons --screen epaper  # Extract the icons of dmell for the screen epaper\n", app_name);
    Dmod_Printf("  %s lib dmlist -o ./dmlist/lib    # Extract static library to specified path\n", app_name);
    Dmod_Printf("  %s lib dmlist            # Extract static library to $DMOD_LIB_DIR or $DMOD_DMF_DIR/lib/dmlist/lib\n", app_name);
    Dmod_Printf("  %s mymodule@1.0          # Download specific version\n", app_name);
    Dmod_Printf("  %s mymodule@>=1.0        # Download version >= 1.0\n", app_name);
    Dmod_Printf("  %s mymodule@>=1.0<=2.0   # Download version in range [1.0, 2.0]\n", app_name);
    Dmod_Printf("  %s -d deps.dmd           # Download all modules from deps.dmd\n", app_name);
    Dmod_Printf("  %s -d deps.dmd --config-dir ./config  # Download modules and copy configs to ./config\n", app_name);
    Dmod_Printf("  %s -d deps.dmd --config-dir ./config -D BOARD=stm32f7  # Use variable substitution in config paths\n", app_name);
    Dmod_Printf("  %s dmclk@0.4 --config board/stm32f746g-disco.ini --config-dir ./config  # Download module with config\n", app_name);
    Dmod_Printf("  %s mymodule --config mcu/config.ini --config-dir ./cfg --config-dest my.ini  # Custom config destination\n", app_name);
    Dmod_Printf("  %s -d deps.dmd --config-map \"driver:./config/drivers;service:./config/services\"  # Route tagged configs (.dmd: module tag=path)\n", app_name);
    Dmod_Printf("  %s -m http://... module  # Use custom manifest\n", app_name);
    Dmod_Printf("  %s --type dmf module     # Prefer dmf files over dmfc\n", app_name);
    Dmod_Printf("  %s -a armv7-cortex-m7 module  # Use arch name directly\n", app_name);
    Dmod_Printf("  %s --cpu-name stm32f746ngh6 --cpu-family stm32f7 module  # Use CPU-specific module\n", app_name);
    Dmod_Printf("  %s --clear-cache         # Clear all cached manifests and packages\n", app_name);
}

/**
 * @brief Print version information
 */
static void PrintVersion() {
    Dmod_Printf("dmf-get version " DMOD_VERSION_STRING "\n");
    Dmod_Printf("DMOD Package Manager\n");
}

/* The big locals of ExtractResourceCommand(): on the heap, not on the stack */
typedef struct {
    Dmod_ManifestEntry_t entry;
    char final_url[1024];
    char resource_dir[512];
    char resource_name[256];
    char zip_path[600];
} ExtractresourcecommandWs_t;
static void ExtractresourcecommandWs_t_Free(ExtractresourcecommandWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Extract and install resource (headers, docs, or lib) from a module package
 *
 * @param module_name Module name
 * @param module_version Module version (can be NULL)
 * @param manifest_ctx Manifest context
 * @param output_dir Output directory
 * @param tools_name Tools name for substitution
 * @param arch_name Architecture name for substitution
 * @param cpu_name CPU name for substitution (can be NULL)
 * @param cpu_family CPU family for substitution (can be NULL)
 * @param resource_key Resource key ("inc" for headers, "docs" for documentation, "lib" for static library)
 * @return 0 on success, non-zero on failure
 */
static int ExtractResourceCommand(const char* module_name, const char* module_version,
                                  Dmod_ManifestContext_t* manifest_ctx,
                                  const char* output_dir, const char* tools_name,
                                  const char* arch_name, const char* cpu_name,
                                  const char* cpu_family, const char* resource_key) {
    ExtractresourcecommandWs_t* ws __attribute__((cleanup(ExtractresourcecommandWs_t_Free))) = Dmod_Malloc(sizeof(ExtractresourcecommandWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return 1;
    }
    // Find module in manifest
    Dmod_ManifestNode_t* node = Dmod_Manifest_FindEntry(manifest_ctx, module_name, module_version, NULL, &ws->entry);
    if (!node) {
        DMOD_LOG_ERROR("Error: Module not found: %s\n", module_name);
        DMOD_LOG_ERROR("  %s\n", Dmod_Manifest_GetError(manifest_ctx));
        return 1;
    }
    
    // Determine which version to use for URL substitution
    const char* version_to_use = module_version ? module_version : 
                                (ws->entry.version[0] ? ws->entry.version : NULL);
    
    // Substitute <version> in URL if needed
    const char* url_ptr = ws->entry.url;
    const char* version_placeholder = strstr(ws->entry.url, "<version>");
    
    if (version_placeholder && !version_to_use) {
        version_to_use = "latest";
    }
    
    if (version_placeholder && version_to_use) {
        size_t prefix_len = version_placeholder - ws->entry.url;
        const char* suffix = version_placeholder + strlen("<version>");
        Dmod_SnPrintf(ws->final_url, sizeof(ws->final_url), "%.*s%s%s",
                     (int)prefix_len, ws->entry.url, version_to_use, suffix);
        url_ptr = ws->final_url;
    }
    
    DMOD_LOG_INFO("Downloading package for %s from: %s\n", resource_key, url_ptr);
    
    // Download the package
    char* download_buffer = NULL;
    size_t download_size = 0;
    if (!DownloadWithCurl(url_ptr, &download_buffer, &download_size, NULL)) {
        DMOD_LOG_ERROR("Failed to download package\n");
        return 1;
    }
    
    // Validate module_name to prevent path traversal
    if (!IsPathSafe(module_name)) {
        DMOD_LOG_ERROR("Invalid module name (contains unsafe characters)\n");
        Dmod_Free(download_buffer);
        return 1;
    }
    
    // Save to temporary file
    Dmod_SnPrintf(ws->resource_name, sizeof(ws->resource_name), "dmod_resource_%s", module_name);
    if (DmfFs_MakeTempDir(ws->resource_name, ws->resource_dir, sizeof(ws->resource_dir)) != 0) {
        DMOD_LOG_ERROR("Failed to create a temporary directory in %s\n", DmfFs_TempDir());
        Dmod_Free(download_buffer);
        return 1;
    }
    Dmod_SnPrintf(ws->zip_path, sizeof(ws->zip_path), "%s/package.zip", ws->resource_dir);
    
    void* zip_file = Dmod_FileOpen(ws->zip_path, "wb");
    if (!zip_file) {
        DMOD_LOG_ERROR("Failed to create temporary file: %s\n", ws->zip_path);
        DmfFs_RemoveTree(ws->resource_dir);
        Dmod_Free(download_buffer);
        return 1;
    }
    
    size_t written = Dmod_FileWrite(download_buffer, 1, download_size, zip_file);
    Dmod_FileClose(zip_file);
    
    if (written != download_size) {
        DMOD_LOG_ERROR("Failed to write complete package to temporary file\n");
        Dmod_Free(download_buffer);
        // Clean up incomplete file
        DmfFs_RemoveTree(ws->resource_dir);
        return 1;
    }
    
    Dmod_Free(download_buffer);
    
    DMOD_LOG_INFO("Package downloaded, extracting %s...\n", resource_key);
    
    // Extract the resource
    bool success = ExtractResourceFromZip(ws->zip_path, output_dir, module_name, resource_key);
    
    // Clean up zip file
    DmfFs_RemoveTree(ws->resource_dir);
    
    if (!success) {
        DMOD_LOG_ERROR("Failed to extract %s from package\n", resource_key);
        return 1;
    }
    
    DMOD_LOG_INFO("Successfully extracted %s to: %s\n", resource_key, output_dir);
    return 0;
}

/**
 * @brief Install a library of the system: an "@builtin" entry of a .dmd
 *
 * Such an entry is not a module: it names a package whose "lib" resource (a static library with a Built-in API) the binary that loads
 * the modules has to link (dmod_link_builtin). With a builtin directory (--builtin-dir, the "builtin" command) its library and headers
 * go there - <dir>/<module>/lib and <dir>/<module>/include - and it is listed in <dir>/builtin.dmd; without one nothing is installed.
 * Its own dependencies are not followed: what a library of the system needs is linked with it.
 *
 * @return 0 on success, non-zero on failure
 */
static int InstallBuiltin(const Dmod_DependencyEntry_t* dep_entry, Dmod_ManifestContext_t* manifest_ctx,
                          const char* tools_name, const char* arch_name, const char* cpu_name,
                          const char* cpu_family, InstallationCounts_t* counts) {
    const char* version = dep_entry->version[0] ? dep_entry->version : NULL;

    if (!g_builtin_dir) {
        DMOD_LOG_INFO("  %s%s%s is a library of the system (@builtin): linked into the binary that loads the modules, not installed\n",
                      dep_entry->name, version ? "@" : "", version ? version : "");
        return 0;
    }

    for (size_t i = 0; i < g_builtin_record_count; i++) {
        if (strcmp(g_builtin_records[i].name, dep_entry->name) == 0) {
            if (strcmp(g_builtin_records[i].version, dep_entry->version) != 0) {
                DMOD_LOG_WARN("  Library of the system %s required as '%s' and as '%s': the first one is installed\n",
                              dep_entry->name, g_builtin_records[i].version, dep_entry->version);
            }
            DMOD_LOG_INFO("  Library of the system already installed: %s\n", dep_entry->name);
            return 0;
        }
    }
    if (g_builtin_record_count >= MAX_BUILTIN_RECORDS) {
        DMOD_LOG_ERROR("  Too many libraries of the system (at most %d)\n", MAX_BUILTIN_RECORDS);
        return 1;
    }
    if (g_builtin_records == NULL) {
        g_builtin_records = (BuiltinRecord_t*)Dmod_Malloc(MAX_BUILTIN_RECORDS * sizeof(BuiltinRecord_t));
        if (g_builtin_records == NULL) {
            DMOD_LOG_ERROR("  Out of memory\n");
            return 1;
        }
    }

    DMOD_LOG_INFO("  Installing the library of the system %s%s%s to %s\n",
                  dep_entry->name, version ? "@" : "", version ? version : "", g_builtin_dir);
    if (ExtractResourceCommand(dep_entry->name, version, manifest_ctx, g_builtin_dir,
                               tools_name, arch_name, cpu_name, cpu_family, "lib") != 0) {
        DMOD_LOG_ERROR("  %s has no library of the system (\"lib\" resource) for this target\n", dep_entry->name);
        return 1;
    }
    if (ExtractResourceCommand(dep_entry->name, version, manifest_ctx, g_builtin_dir,
                               tools_name, arch_name, cpu_name, cpu_family, "inc") != 0) {
        DMOD_LOG_WARN("  %s: no headers installed with its library of the system\n", dep_entry->name);
    }

    BuiltinRecord_t* record = &g_builtin_records[g_builtin_record_count++];
    strcpy(record->name, dep_entry->name);
    strcpy(record->version, dep_entry->version);

    Dmod_Printf("Installed library of the system: %s%s%s\n", dep_entry->name, version ? "@" : "", version ? version : "");
    if (counts) {
        counts->success_count++;
    }
    return 0;
}

/* The big locals of WriteBuiltinList(): on the heap, not on the stack */
typedef struct {
    char list_path[DMOD_RESOURCE_MAX_PATH_LEN + 16];
} WritebuiltinlistWs_t;
static void WritebuiltinlistWs_t_Free(WritebuiltinlistWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Write <builtin dir>/builtin.dmd: the libraries of the system installed in this run, one "@builtin" entry each
 *
 * This is what a build reads to link them (dmod_link_builtin DEPENDENCIES); it is written even when there are none.
 */
static bool WriteBuiltinList(void) {
    WritebuiltinlistWs_t* ws __attribute__((cleanup(WritebuiltinlistWs_t_Free))) = Dmod_Malloc(sizeof(WritebuiltinlistWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return false;
    }
    if (!g_builtin_dir) {
        return true;
    }
    if (!EnsureDirectory(g_builtin_dir)) {
        return false;
    }
    Dmod_SnPrintf(ws->list_path, sizeof(ws->list_path), "%s/builtin.dmd", g_builtin_dir);
    void* list = Dmod_FileOpen(ws->list_path, "w");
    if (!list) {
        DMOD_LOG_ERROR("Failed to write the list of the libraries of the system: %s\n", ws->list_path);
        return false;
    }
    bool ok = Dmod_FPrintf(list, "# Libraries of the system installed by dmf-get: <module>/lib/lib<module>.a and <module>/include\n") >= 0;
    for (size_t i = 0; i < g_builtin_record_count; i++) {
        ok = Dmod_FPrintf(list, "%s%s%s @builtin\n", g_builtin_records[i].name,
                          g_builtin_records[i].version[0] ? "@" : "", g_builtin_records[i].version) >= 0 && ok;
    }
    Dmod_FileClose(list);
    if (!ok) {
        DMOD_LOG_ERROR("Failed to write the list of the libraries of the system: %s\n", ws->list_path);
    }
    return ok;
}

/* The big locals of DownloadModule(): on the heap, not on the stack */
typedef struct {
    Dmod_ManifestEntry_t entry;
    char final_url[1024];
    char output_file[512];
    char final_module_path[512];
    char dmd_file_path[512];
} DownloadmoduleWs_t;
static void DownloadmoduleWs_t_Free(DownloadmoduleWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Download a single module
 * 
 * @param module_name Module name
 * @param module_version Module version (can be NULL)
 * @param manifest_ctx Manifest context
 * @param output_dir Output directory
 * @param tools_name Tools name for substitution
 * @param arch_name Architecture name for substitution
 * @param cpu_name CPU name for substitution (can be NULL)
 * @param cpu_family CPU family for substitution (can be NULL)
 * @param preferred_type Preferred file type (dmf or dmfc)
 * @param download_dependencies Whether to download dependencies
 * @param default_manifest Default manifest URL
 * @param ignore_missing Whether to ignore missing modules (continue on arch mismatch)
 * @param mini_mode If true, only install dmf/dmfc files (ignore other resources from .dmr)
 * @param auto_accept_license If true, automatically accept license without prompting
 * @param counts Pointer to installation counts (can be NULL)
 * @return 0 on success, non-zero on failure
 */
static int DownloadModule(const char* module_name, const char* module_version,
                          Dmod_ManifestContext_t* manifest_ctx, 
                          const char* output_dir, const char* tools_name,
                          const char* arch_name, const char* cpu_name,
                          const char* cpu_family, const char* preferred_type,
                          bool download_dependencies, const char* default_manifest,
                          bool ignore_missing, bool skip_dmod_ver_check,
                          bool mini_mode, bool auto_accept_license,
                          InstallationCounts_t* counts, const char* screen) {
    DownloadmoduleWs_t* ws __attribute__((cleanup(DownloadmoduleWs_t_Free))) = Dmod_Malloc(sizeof(DownloadmoduleWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return 1;
    }
    ModuleVisitState_t existing_state;
    if (GetModuleVisitState(module_name, module_version, &existing_state, screen)) {
        if (existing_state == MODULE_VISIT_PROCESSING) {
            DMOD_LOG_WARN("Detected dependency cycle for %s%s%s - skipping\n",
                          module_name,
                          (module_version && module_version[0] != '\0') ? "@" : "",
                          (module_version && module_version[0] != '\0') ? module_version : "");
        } else {
            DMOD_LOG_INFO("Dependency already processed: %s%s%s\n",
                          module_name,
                          (module_version && module_version[0] != '\0') ? "@" : "",
                          (module_version && module_version[0] != '\0') ? module_version : "");
        }
        return 0;
    }

    if (!SetModuleVisitState(module_name, module_version, MODULE_VISIT_PROCESSING, screen)) {
        DMOD_LOG_ERROR("Failed to track dependency state for %s%s%s\n",
                       module_name,
                       (module_version && module_version[0] != '\0') ? "@" : "",
                       (module_version && module_version[0] != '\0') ? module_version : "");
        return 1;
    }

    // Try to find entries for this module, checking architecture for each
    Dmod_ManifestNode_t* last_node = NULL;
    bool found_any = false;
    
    // Get current DMOD version for compatibility checking
    Dmod_SemanticVersion_t current_dmod_version;
    GetCurrentDmodVersion(&current_dmod_version);
    
    while (true) {
        // Find next entry matching the module name
        Dmod_ManifestNode_t* current_node = Dmod_Manifest_FindEntry(manifest_ctx, module_name, module_version, last_node, &ws->entry);
        if (!current_node) {
            // No more entries found
            if (!found_any) {
                DMOD_LOG_ERROR("Error: %s\n", Dmod_Manifest_GetError(manifest_ctx));
                return FinalizeModuleDownload(module_name, module_version, ignore_missing ? 0 : 1, screen);
            } else {
                // We tried all entries but none matched architecture
                DMOD_LOG_ERROR("Error: No compatible architecture found for module: %s\n", module_name);
                return FinalizeModuleDownload(module_name, module_version, ignore_missing ? 0 : 1, screen);
            }
        }
        
        found_any = true;
        last_node = current_node;
        
        // Check DMOD version compatibility
        if (!skip_dmod_ver_check) {
            if (!Dmod_Manifest_IsEntryCompatible(&ws->entry, &current_dmod_version)) {
                char entry_ver_str[32];
                char current_ver_str[32];
                Dmod_Version_ToString(&ws->entry.dmod_version, entry_ver_str, sizeof(entry_ver_str));
                Dmod_Version_ToString(&current_dmod_version, current_ver_str, sizeof(current_ver_str));
                
                DMOD_LOG_WARN("Skipping entry for %s: requires DMOD %s but current is %s (incompatible major version)\n",
                             module_name, entry_ver_str, current_ver_str);
                continue; // Try next entry
            }
        }
    
        // Determine which version to use for URL substitution
        const char* version_to_use = module_version ? module_version : 
                                    (ws->entry.version[0] ? ws->entry.version : NULL);
        
        // Substitute <version> in URL if needed
        const char* url_ptr = ws->entry.url;
        const char* version_placeholder = strstr(ws->entry.url, "<version>");
        
        // Check if version is required but not provided
        if (version_placeholder && !version_to_use) {
            // Use "latest" as default version when required
            version_to_use = "latest";
            DMOD_LOG_INFO("Version required but not specified, using 'latest'\n");
        }
        
        if (version_placeholder && version_to_use) {
            // Need to substitute <version>
            char* dst = ws->final_url;
            const char* src = ws->entry.url;
            char* dst_end = ws->final_url + sizeof(ws->final_url) - 1;
            
            while (*src && dst < dst_end) {
                if (strncmp(src, "<version>", 9) == 0) {
                    size_t len = strlen(version_to_use);
                    if (dst + len >= dst_end) break;
                    strcpy(dst, version_to_use);
                    dst += len;
                    src += 9;
                } else {
                    *dst++ = *src++;
                }
            }
            *dst = '\0';
            url_ptr = ws->final_url;
        }
        
        DMOD_LOG_INFO("Found: %s%s%s at %s\n", 
            ws->entry.name,
            version_to_use ? "@" : "",
            version_to_use ? version_to_use : "",
            url_ptr);
        
        // Determine output file name and extension
        const char* url = url_ptr;
        const char* ext = strrchr(url, '.');
        const char* download_dir = output_dir;
        if (g_package_dir && ext && (strcmp(ext, ".zip") == 0 || strcmp(ext, ".dmp") == 0)) {
            download_dir = g_package_dir;
        }
        int output_path_len;

        if (ext && (strcmp(ext, ".dmf") == 0 || strcmp(ext, ".dmfc") == 0 || 
                    strcmp(ext, ".zip") == 0 || strcmp(ext, ".dmp") == 0)) {
            output_path_len = Dmod_SnPrintf(ws->output_file, sizeof(ws->output_file), "%s/%s%s%s%s",
                    download_dir, ws->entry.name,
                    version_to_use ? "-" : "",
                    version_to_use ? version_to_use : "",
                    ext);
        } else {
            // Default to .dmf if no extension
            output_path_len = Dmod_SnPrintf(ws->output_file, sizeof(ws->output_file), "%s/%s%s%s.dmf",
                    download_dir, ws->entry.name,
                    version_to_use ? "-" : "",
                    version_to_use ? version_to_use : "");
        }
        
        if (output_path_len < 0 || (size_t)output_path_len >= sizeof(ws->output_file)) {
            DMOD_LOG_ERROR("Download destination is too long\n");
            return FinalizeModuleDownload(module_name, module_version, 1, screen);
        }

        // Check if file already exists
        bool already_exists = (Dmod_Access(ws->output_file, DMOD_F_OK) == 0);
        if (already_exists) {
            DMOD_LOG_INFO("File already exists, skipping download: %s\n", ws->output_file);
        } else {
            // Download the file
            if (!DownloadFile(url, ws->output_file)) {
                DMOD_LOG_ERROR("Error: Failed to download module\n");
                return FinalizeModuleDownload(module_name, module_version, 1, screen);
            }
        }
        
        ws->dmd_file_path[0] = '\0';
        
        // If it's a ZIP file, extract it and find the DMF/DMFC file
        if (ext && strcmp(ext, ".zip") == 0) {
            if (!ExtractZipAndFindModule(ws->output_file, output_dir, ws->entry.name, preferred_type,
                                        mini_mode, auto_accept_license,
                                        ws->final_module_path, sizeof(ws->final_module_path),
                                        ws->dmd_file_path, sizeof(ws->dmd_file_path), screen)) {
                DMOD_LOG_ERROR("Error: Failed to extract and find module from ZIP\n");
                Dmod_FileRemove(ws->output_file);
                return FinalizeModuleDownload(module_name, module_version, 1, screen);
            }
            // ExtractZipAndFindModule already prints where it was installed
        } else {
            DMOD_LOG_INFO("Module installed to: %s\n", ws->output_file);
            strncpy(ws->final_module_path, ws->output_file, sizeof(ws->final_module_path) - 1);
            ws->final_module_path[sizeof(ws->final_module_path) - 1] = '\0';
        }
        
        // Verify architecture matches expected architecture
        if (!already_exists && arch_name != NULL && arch_name[0] != '\0') {
            char package_arch[DMOD_MAX_ARCH_NAME_LENGTH];
#if DMOD_SYSTEM_EN == ON
            bool arch_read = Dmod_GetFileArchitecture(ws->final_module_path, package_arch, sizeof(package_arch));
#else
            // A module cannot read the architecture of a file (the loader does that); the package was chosen by
            // <arch_name> of the manifest, which is the architecture of this system.
            bool arch_read = true;
            Dmod_SnPrintf(package_arch, sizeof(package_arch), "%s", arch_name);
#endif
            bool arch_valid = arch_read && strcmp(package_arch, arch_name) == 0;
            bool can_use = arch_valid;
            if (!can_use) {
                if(!arch_read) {
                    DMOD_LOG_WARN("Could not read architecture from module file: %s\n", ws->final_module_path);
                }
                else if(!arch_valid) {
                    DMOD_LOG_WARN("Module architecture '%s' does not match expected '%s'\n", 
                        package_arch, arch_name);
                }
                DMOD_LOG_INFO("Removing incompatible module file and continuing search: %s\n", ws->final_module_path);

                // Delete the incompatible file
                Dmod_FileRemove(ws->final_module_path);
                
                // Also remove .dmd file if it exists
                if (ws->dmd_file_path[0] != '\0') {
                    Dmod_FileRemove(ws->dmd_file_path);
                }
                continue;  // Try next entry in manifest
            } 
            DMOD_LOG_VERBOSE("Module architecture '%s' matches expected '%s'\n", 
                package_arch, arch_name);
        }
        
        // Architecture matches or check not required - process dependencies and return success
        if (download_dependencies && !already_exists) {
            DMOD_LOG_INFO("Processing dependencies for %s\n", ws->entry.name);
            int dep_result = ProcessModuleDependencies(
                ws->final_module_path,
                ws->dmd_file_path[0] != '\0' ? ws->dmd_file_path : NULL,
                output_dir,
                tools_name,
                arch_name,
                cpu_name,
                cpu_family,
                preferred_type,
                default_manifest,
                ignore_missing,
                skip_dmod_ver_check,
                mini_mode,
                auto_accept_license,
                counts,
                screen
            );
            
            if (dep_result > 0) {
                DMOD_LOG_WARN("%d dependencies failed to download\n", dep_result);
                return FinalizeModuleDownload(module_name, module_version, 1, screen);
            }
        }
        
        // Print installed package and update counts (only if not already existed)
        if (!already_exists && counts) {
            Dmod_Printf("Installed: %s", ws->entry.name);
            if (version_to_use && version_to_use[0]) {
                Dmod_Printf("@%s", version_to_use);
            }
            Dmod_Printf("\n");
            counts->success_count++;
        }
        
        return FinalizeModuleDownload(module_name, module_version, 0, screen);  // Success - found and installed compatible module
    } // end while loop
    return FinalizeModuleDownload(module_name, module_version, -1, screen);  // Should not reach here
}

/* The big locals of RunCommand(): on the heap, not on the stack */
typedef struct {
    char module_name[256];
    char default_output_dir[1024];
    char builtin_staging_dir[512];
    char default_builtin_dir[1024];
    Dmod_DependencyEntry_t dep_entry;
} RuncommandWs_t;
static void RuncommandWs_t_Free(RuncommandWs_t** ws) { Dmod_Free(*ws); }

/**
 * @brief Parses the command line and does what it asks
 */
static int RunCommand(int argc, char* argv[])
{
    RuncommandWs_t* ws __attribute__((cleanup(RuncommandWs_t_Free))) = Dmod_Malloc(sizeof(RuncommandWs_t));
    if (ws == NULL) {
        DMOD_LOG_ERROR("Out of memory\n");
        return 1;
    }
    const char* screen = Dmod_GetEnv("DMOD_SCREEN");
    // Parse command line arguments
    const char* module_spec = NULL;
    const char* dependencies_path = NULL;
    const char* manifest_path = NULL;
    const char* output_dir = NULL;
    const char* config_dir = NULL;
    const char* config_file = NULL;  // Configuration file to copy for single module
    const char* config_dest_name = NULL;  // Custom destination name for config file
    const char* tools_name = NULL;
    const char* arch_name = NULL;
    const char* cpu_name = NULL;
    const char* cpu_family = NULL;
    const char* preferred_type = "dmfc";  // Prefer compressed modules, fall back to dmf
    const char* command = NULL;  // Command: install (default), headers, docs, or lib
    bool no_dependencies = false;
    bool ignore_missing = false;
    bool skip_arch_check = false;
    bool skip_dmod_ver_check = false;
    bool mini_mode = false;
    bool auto_accept_license = false;  // -y flag for automatic license acceptance
    bool no_fallback = false;  // --no-fallback flag to disable public manifest fallback
    
    Dmod_SetLogLevel(Dmod_LogLevel_Info);
#if DMOD_SYSTEM_EN == ON
    Dmod_SetCrossplatformMode(true);
#endif
    
    // The authentication header from the environment (the option overrides it)
    const char* auth_env = Dmod_GetEnv(ENV_AUTH_HEADER);
    if (auth_env && auth_env[0] != '\0' && !SetAuthHeader(auth_env)) {
        return 1;
    }

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            PrintUsage(argv[0]);
            return 0;
        }
        else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            PrintVersion();
            return 0;
        }
        else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--dependencies") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            dependencies_path = argv[i];
        }
        else if (strcmp(argv[i], "-m") == 0 || strcmp(argv[i], "--manifest") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            manifest_path = argv[i];
        }
        else if (strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--output-dir") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            output_dir = argv[i];
        }
        else if (strcmp(argv[i], "--config-dir") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            config_dir = argv[i];
        }
        else if (strcmp(argv[i], "--screen") == 0) {
            if (++i >= argc || !Dmod_Screen_IsValid(argv[i])) {
                DMOD_LOG_ERROR("--screen requires a variant identifier (up to 127 characters)\n");
                return 1;
            }
            screen = argv[i];
        }
        else if (strcmp(argv[i], "--views-dir") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: --views-dir requires an argument\n");
                return 1;
            }
            g_views_dir = argv[i];
        }
        else if (strcmp(argv[i], "--package-dir") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: --package-dir requires an argument\n");
                return 1;
            }
            g_package_dir = argv[i];
        }
        else if (strcmp(argv[i], "--builtin-dir") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: --builtin-dir requires an argument\n");
                return 1;
            }
            g_builtin_dir = argv[i];
        }
        else if (strcmp(argv[i], "--icons-dir") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: --icons-dir requires an argument\n");
                return 1;
            }
            g_icons_dir = argv[i];
        }
        else if (strcmp(argv[i], "--license-dir") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: --license-dir requires an argument\n");
                return 1;
            }
            g_license_dir = argv[i];
        }
        else if (strcmp(argv[i], "--config") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            config_file = argv[i];
        }
        else if (strcmp(argv[i], "--config-dest") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            config_dest_name = argv[i];
        }
        else if (strcmp(argv[i], "--config-map") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            if (!ParseConfigMap(argv[i])) {
                PrintUsage(argv[0]);
                return 1;
            }
        }
        else if (strcmp(argv[i], "-D") == 0 || strcmp(argv[i], "--define") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            // Parse VAR=value format
            char* equals = strchr(argv[i], '=');
            if (!equals) {
                DMOD_LOG_ERROR("Error: --define requires format VAR=value, got: %s\n", argv[i]);
                return 1;
            }
            
            // Extract variable name and value
            size_t name_len = equals - argv[i];
            char var_name[128];
            if (name_len >= sizeof(var_name)) {
                DMOD_LOG_ERROR("Error: Variable name too long: %s\n", argv[i]);
                return 1;
            }
            
            strncpy(var_name, argv[i], name_len);
            var_name[name_len] = '\0';
            
            const char* var_value = equals + 1;
            
            if (!AddUserVariable(var_name, var_value)) {
                DMOD_LOG_ERROR("Error: Too many variables defined (max %d)\n", MAX_USER_VARIABLES);
                return 1;
            }
            
            DMOD_LOG_INFO("Defined variable: %s=%s\n", var_name, var_value);
        }
        else if (strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "--tools-name") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            tools_name = argv[i];
        }
        else if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "--arch-name") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            arch_name = argv[i];
        }
        else if (strcmp(argv[i], "--cpu-name") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            cpu_name = argv[i];
        }
        else if (strcmp(argv[i], "--cpu-family") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            cpu_family = argv[i];
        }
        else if (strcmp(argv[i], "--type") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            if (strcmp(argv[i], "dmf") != 0 && strcmp(argv[i], "dmfc") != 0) {
                DMOD_LOG_ERROR("Error: --type must be either 'dmf' or 'dmfc'\n");
                return 1;
            }
            preferred_type = argv[i];
        }
        else if (strcmp(argv[i], "--no-dependencies") == 0) {
            no_dependencies = true;
        }
        else if (strcmp(argv[i], "--ignore-missing") == 0) {
            ignore_missing = true;
        }
        else if (strcmp(argv[i], "--skip-arch-check") == 0) {
            skip_arch_check = true;
        }
        else if (strcmp(argv[i], "--skip-dmod-ver-check") == 0) {
            skip_dmod_ver_check = true;
        }
        else if (strcmp(argv[i], "--mini") == 0) {
            mini_mode = true;
        }
        else if (strcmp(argv[i], "--no-fallback") == 0) {
            no_fallback = true;
        }
        else if (strcmp(argv[i], "--auth-header") == 0) {
            if (++i >= argc) {
                DMOD_LOG_ERROR("Error: %s requires an argument\n", argv[i-1]);
                return 1;
            }
            if (!SetAuthHeader(argv[i])) {
                return 1;
            }
        }
        else if (strcmp(argv[i], "-y") == 0 || strcmp(argv[i], "--yes") == 0) {
            auto_accept_license = true;
        }
        else if (strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--clear-cache") == 0) {
            if (!ClearCache()) {
                return 1;
            }
            Dmod_Printf("Cache cleared successfully\n");
            return 0;
        }
        else if (strcmp(argv[i], "--verbose") == 0) {
            Dmod_SetLogLevel(Dmod_LogLevel_Verbose);
        }
        else if (argv[i][0] == '-') {
            DMOD_LOG_ERROR("Error: Unknown option: %s\n", argv[i]);
            PrintUsage(argv[0]);
            return 1;
        }
        else {
            // Handle subcommands: install, headers, docs, lib
            // Check if this is a command keyword
            if (!command && !module_spec) {
                // "builtin" is always the command: it is used with -d as well as with a module
                if (strcmp(argv[i], "builtin") == 0) {
                    command = argv[i];
                    continue;
                }
                if (strcmp(argv[i], "install") == 0 ||
                    strcmp(argv[i], "headers") == 0 ||
                    strcmp(argv[i], "docs") == 0 ||
                    strcmp(argv[i], "icon") == 0 ||
                    strcmp(argv[i], "lib") == 0) {
                    // Check if there's another positional argument after this command
                    bool has_more_positional = false;
                    for (int j = i + 1; j < argc; j++) {
                        if (argv[j][0] != '-') {
                            has_more_positional = true;
                            break;
                        }
                    }
                    if (has_more_positional) {
                        command = argv[i];
                        continue;  // Skip the command keyword
                    }
                    // If no more positional args, treat as module name
                }
            }
            
            if (module_spec) {
                DMOD_LOG_ERROR("Error: Multiple module names specified\n");
                return 1;
            }
            module_spec = argv[i];
        }
    }

    if (screen && *screen && !Dmod_Screen_IsValid(screen)) {
        DMOD_LOG_ERROR("Invalid DMOD_SCREEN: %s\n", screen);
        return 1;
    }
    g_screen = (screen && *screen) ? screen : NULL;
    if (!g_views_dir) {
        g_views_dir = Dmod_GetEnv(ENV_VIEWS_DIR);
    }
    if (!g_icons_dir) {
        g_icons_dir = Dmod_GetEnv(ENV_ICONS_DIR);
        if (g_icons_dir && g_icons_dir[0] == '\0') {
            g_icons_dir = NULL;
        }
    }
    if (g_icons_dir && (!IsPathSafe(g_icons_dir) || strlen(g_icons_dir) >= DMOD_RESOURCE_MAX_PATH_LEN)) {
        DMOD_LOG_ERROR("Error: --icons-dir requires a safe path shorter than %d characters\n", DMOD_RESOURCE_MAX_PATH_LEN);
        return 1;
    }
    if (!g_license_dir) {
        g_license_dir = Dmod_GetEnv(ENV_LICENSE_DIR);
        if (g_license_dir && g_license_dir[0] == '\0') {
            g_license_dir = NULL;
        }
    }
    if (g_license_dir && (g_license_dir[0] == '\0' || !IsPathSafe(g_license_dir) ||
                          strlen(g_license_dir) >= DMOD_RESOURCE_MAX_PATH_LEN)) {
        DMOD_LOG_ERROR("Error: --license-dir requires a non-empty, safe path shorter than %d characters\n",
                       DMOD_RESOURCE_MAX_PATH_LEN);
        return 1;
    }
    
    if (!g_builtin_dir) {
        g_builtin_dir = Dmod_GetEnv(ENV_BUILTIN_DIR);
        if (g_builtin_dir && g_builtin_dir[0] == '\0') {
            g_builtin_dir = NULL;
        }
    }

    if (!g_package_dir) {
        g_package_dir = Dmod_GetEnv(ENV_PACKAGE_DIR);
        if (g_package_dir && g_package_dir[0] == '\0') {
            g_package_dir = NULL;
        }
    }
    if (g_package_dir && (g_package_dir[0] == '\0' || !IsPathSafe(g_package_dir) ||
                          strlen(g_package_dir) >= DMOD_RESOURCE_MAX_PATH_LEN)) {
        DMOD_LOG_ERROR("Error: --package-dir requires a non-empty, safe path shorter than %d characters\n",
                       DMOD_RESOURCE_MAX_PATH_LEN);
        return 1;
    }

    if (!module_spec && !dependencies_path) {
        DMOD_LOG_ERROR("Error: No module name or dependencies file specified\n");
        PrintUsage(argv[0]);
        return 1;
    }
    
    if (module_spec && dependencies_path) {
        DMOD_LOG_ERROR("Error: Cannot specify both module name and dependencies file\n");
        PrintUsage(argv[0]);
        return 1;
    }
    
    // Validate --config option usage
    if (config_file) {
        if (!config_dir) {
            DMOD_LOG_ERROR("Error: --config requires --config-dir to be specified\n");
            PrintUsage(argv[0]);
            return 1;
        }
        if (dependencies_path) {
            DMOD_LOG_ERROR("Error: --config cannot be used with -d/--dependencies\n");
            DMOD_LOG_ERROR("       Use configuration syntax in .dmd file instead\n");
            PrintUsage(argv[0]);
            return 1;
        }
        if (command && (strcmp(command, "headers") == 0 || strcmp(command, "docs") == 0 ||
                        strcmp(command, "icon") == 0 || strcmp(command, "lib") == 0)) {
            DMOD_LOG_ERROR("Error: --config cannot be used with %s command\n", command);
            PrintUsage(argv[0]);
            return 1;
        }
    }
    
    if (config_dest_name && !config_file) {
        DMOD_LOG_ERROR("Error: --config-dest requires --config to be specified\n");
        PrintUsage(argv[0]);
        return 1;
    }

    if (g_config_map_count > 0 && !dependencies_path) {
        DMOD_LOG_ERROR("Error: --config-map requires -d/--dependencies\n");
        PrintUsage(argv[0]);
        return 1;
    }

    // Initialize curl
    curl_global_init(CURL_GLOBAL_DEFAULT);
    
    // Handle headers, docs, icon, and lib commands
    if (command && (strcmp(command, "headers") == 0 || strcmp(command, "docs") == 0 ||
                     strcmp(command, "icon") == 0 || strcmp(command, "lib") == 0)) {
        if (!module_spec) {
            DMOD_LOG_ERROR("Error: No module name specified for %s command\n", command);
            PrintUsage(argv[0]);
            curl_global_cleanup();
            return 1;
        }
        
        if (dependencies_path) {
            DMOD_LOG_ERROR("Error: Cannot use %s command with dependencies file\n", command);
            curl_global_cleanup();
            return 1;
        }
        
        // Parse module name and version first
        char module_version[128] = "";
        strncpy(ws->module_name, module_spec, sizeof(ws->module_name) - 1);
        ws->module_name[sizeof(ws->module_name) - 1] = '\0';
        
        char* version_sep = strchr(ws->module_name, '@');
        if (version_sep) {
            *version_sep = '\0';
            strncpy(module_version, version_sep + 1, sizeof(module_version) - 1);
            module_version[sizeof(module_version) - 1] = '\0';
        }
        
        // Determine output directory based on command
        const char* resource_key;
        if (strcmp(command, "headers") == 0) {
            resource_key = "inc";
            if (!output_dir) {
                output_dir = Dmod_GetEnv(ENV_INC_DIR);
                if (!output_dir) {
                    // Default to $DMOD_DMF_DIR/inc - NOT $DMOD_DMF_DIR/<module_name>/inc:
                    // the .dmr's own "inc=./include => ${destination}/${module}/include"
                    // entry already adds "<module_name>/include" on top of this, matching
                    // what dmod_link_modules() passes via -o in CMake (see
                    // docs/cmake-functions.md: headers land at
                    // ${DMOD_DMF_DIR}/inc/<module_name>/include/). Pre-adding the module
                    // name here would duplicate it in the final installed path.
                    const char* dmf_dir = GetEnvOrDefault(ENV_DMF_DIR, DEFAULT_DMF_DIR);
                    Dmod_SnPrintf(ws->default_output_dir, sizeof(ws->default_output_dir), "%s/inc", dmf_dir);
                    output_dir = ws->default_output_dir;
                    DMOD_LOG_INFO("No output directory specified, using default: %s\n", output_dir);
                }
            }
        } else if (strcmp(command, "icon") == 0) {
            // The icons go to the icons directory (-o, --icons-dir, $DMOD_ICONS_DIR, otherwise $DMOD_DMF_DIR/icons): the .dmr
            // says the rest (<dir>/<module>.dmvi, <dir>/<variant>/<module>.dmvi - see ${icons_dir})
            resource_key = "icon";
            if (!output_dir) {
                output_dir = g_icons_dir;
            }
            if (!output_dir) {
                const char* dmf_dir = GetEnvOrDefault(ENV_DMF_DIR, DEFAULT_DMF_DIR);
                Dmod_SnPrintf(ws->default_output_dir, sizeof(ws->default_output_dir), "%s/icons", dmf_dir);
                output_dir = ws->default_output_dir;
                DMOD_LOG_INFO("No output directory specified, using default: %s\n", output_dir);
            }
        } else if (strcmp(command, "lib") == 0) {
            resource_key = "lib";
            if (!output_dir) {
                output_dir = Dmod_GetEnv(ENV_LIB_DIR);
                if (!output_dir) {
                    // Default to $DMOD_DMF_DIR/lib - NOT $DMOD_DMF_DIR/<module_name>/lib:
                    // the .dmr's own "lib=./lib/lib<module>.a => ${destination}/${module}/lib/..."
                    // entry already adds "<module_name>/lib" on top of this (same convention
                    // as the "headers" command above). Pre-adding the module name here would
                    // duplicate it in the final installed path.
                    const char* dmf_dir = GetEnvOrDefault(ENV_DMF_DIR, DEFAULT_DMF_DIR);
                    Dmod_SnPrintf(ws->default_output_dir, sizeof(ws->default_output_dir), "%s/lib", dmf_dir);
                    output_dir = ws->default_output_dir;
                    DMOD_LOG_INFO("No output directory specified, using default: %s\n", output_dir);
                }
            }
        } else { // docs
            resource_key = "docs";
            if (!output_dir) {
                output_dir = Dmod_GetEnv(ENV_DOC_DIR);
                if (!output_dir) {
                    // Default to $DMOD_DMF_DIR - NOT $DMOD_DMF_DIR/<module_name>/docs:
                    // the .dmr's own "docs=./docs => ${destination}/${module}/docs" entry
                    // already adds "<module_name>/docs" on top of this (same convention
                    // "dmf-get install" uses), so pre-adding it here would duplicate it in
                    // the final installed path - see dmf-man's own lookup pattern
                    // (<dmf_dir>/<module>/docs/<file>.md), which this must match.
                    output_dir = GetEnvOrDefault(ENV_DMF_DIR, DEFAULT_DMF_DIR);
                    DMOD_LOG_INFO("No output directory specified, using default: %s\n", output_dir);
                }
            }
        }
        
        // Get manifest path
        if (!manifest_path) {
            manifest_path = Dmod_GetEnv(ENV_MANIFEST);
            if (!manifest_path) {
                const char* dmf_dir = GetEnvOrDefault(ENV_DMF_DIR, DEFAULT_DMF_DIR);
                const char* dmfc_dir = GetEnvOrDefault(ENV_DMFC_DIR, DEFAULT_DMFC_DIR);
                
                char* found_manifest = FindManifest(dmf_dir, dmfc_dir);
                if (found_manifest) {
                    manifest_path = found_manifest;
                    DMOD_LOG_INFO("Using manifest: %s\n", manifest_path);
                } else {
                    manifest_path = DEFAULT_MANIFEST_URL;
                    DMOD_LOG_INFO("Using default manifest: %s\n", manifest_path);
                }
            }
        }
        
        // Get configuration
        if (!tools_name) {
            tools_name = GetEnvOrDefault(ENV_TOOLS_NAME, "arch/x86_64");
        }
        
        char arch_buffer[DMOD_MAX_ARCH_NAME_LENGTH];
        if (tools_name && !arch_name) {
            strcpy(arch_buffer, tools_name);
            char* start = arch_buffer;
            if (strncmp(start, "arch/", 5) == 0) {
                start += 5;
            }
            for (char* p = start; *p; p++) {
                if (*p == '/') {
                    *p = '-';
                }
            }
            arch_name = start;
        }
        
        // Initialize manifest parser
        Dmod_ManifestContext_t* manifest_ctx = Dmod_Manifest_Init(tools_name, arch_name, cpu_name, cpu_family, DownloadWithCurl, NULL);
        if (!manifest_ctx) {
            DMOD_LOG_ERROR("Error: Failed to initialize manifest parser\n");
            curl_global_cleanup();
            return 1;
        }
        
        // Parse manifest
        bool manifest_parse_success = false;
        if (strncmp(manifest_path, "http://", 7) == 0 || 
            strncmp(manifest_path, "https://", 8) == 0) {
            manifest_parse_success = Dmod_Manifest_ParseUrl(manifest_ctx, manifest_path);
        } else {
            manifest_parse_success = Dmod_Manifest_ParseFile(manifest_ctx, manifest_path);
        }
        
        if (!manifest_parse_success) {
            DMOD_LOG_ERROR("Error: Failed to parse manifest: %s\n", 
                    Dmod_Manifest_GetError(manifest_ctx));
            Dmod_Manifest_Free(manifest_ctx);
            curl_global_cleanup();
            return 1;
        }
        
        // Select context: use provided manifest first; fall back to public manifest if needed
        Dmod_ManifestContext_t* fallback_manifest_ctx = NULL;
        Dmod_ManifestContext_t* active_manifest_ctx = GetContextForModule(
            manifest_ctx, &fallback_manifest_ctx, manifest_path, ws->module_name,
            module_version[0] ? module_version : NULL,
            tools_name, arch_name, cpu_name, cpu_family, no_fallback);
        if (!active_manifest_ctx) {
            Dmod_Manifest_Free(manifest_ctx);
            if (fallback_manifest_ctx) Dmod_Manifest_Free(fallback_manifest_ctx);
            curl_global_cleanup();
            return 1;
        }
        
        // Extract the resource
        int result = ExtractResourceCommand(
            ws->module_name,
            module_version[0] ? module_version : NULL,
            active_manifest_ctx,
            output_dir,
            tools_name,
            arch_name,
            cpu_name,
            cpu_family,
            resource_key
        );
        
        Dmod_Manifest_Free(manifest_ctx);
        if (fallback_manifest_ctx) Dmod_Manifest_Free(fallback_manifest_ctx);
        curl_global_cleanup();
        return result;
    }
    
    // "builtin": only the libraries of the system that the modules need. The modules are installed to a temporary directory - their
    // .dmd files are in their packages - and removed at the end; the output directory is the directory of the libraries
    bool builtin_command = command && strcmp(command, "builtin") == 0;
    if (builtin_command) {
        if (output_dir) {
            g_builtin_dir = output_dir;
        } else if (!g_builtin_dir) {
            const char* dmf_dir = GetEnvOrDefault(ENV_DMF_DIR, DEFAULT_DMF_DIR);
            Dmod_SnPrintf(ws->default_builtin_dir, sizeof(ws->default_builtin_dir), "%s/builtin", dmf_dir);
            g_builtin_dir = ws->default_builtin_dir;
        }
        if (config_dir || g_config_map_count > 0) {
            DMOD_LOG_ERROR("Error: the builtin command installs no configuration (--config-dir, --config-map)\n");
            curl_global_cleanup();
            return 1;
        }
        if (DmfFs_MakeTempDir("dmf-get-builtin", ws->builtin_staging_dir, sizeof(ws->builtin_staging_dir)) != 0) {
            DMOD_LOG_ERROR("Error: Failed to create a temporary directory for the modules\n");
            curl_global_cleanup();
            return 1;
        }
        output_dir = ws->builtin_staging_dir;
        mini_mode = true;
        auto_accept_license = true;     // nothing of the modules is kept
        g_views_dir = NULL;
        g_icons_dir = NULL;
        g_license_dir = NULL;
        g_package_dir = NULL;
    }
    if (g_builtin_dir && (g_builtin_dir[0] == '\0' || !IsPathSafe(g_builtin_dir) ||
                          strlen(g_builtin_dir) >= DMOD_RESOURCE_MAX_PATH_LEN)) {
        DMOD_LOG_ERROR("Error: --builtin-dir requires a non-empty, safe path shorter than %d characters\n",
                       DMOD_RESOURCE_MAX_PATH_LEN);
        if (builtin_command) Dmod_RemoveDir(ws->builtin_staging_dir);
        curl_global_cleanup();
        return 1;
    }

    // If arch_name not specified, default to system architecture
    if (!arch_name && !skip_arch_check && !tools_name) {
        arch_name = DMOD_ARCH;
    }

    // Get configuration
    if (!tools_name) {
        tools_name = GetEnvOrDefault(ENV_TOOLS_NAME, "arch/x86_64");
    }

    char arch_buffer[DMOD_MAX_ARCH_NAME_LENGTH];
    if(tools_name && !arch_name && !skip_arch_check) {
        strcpy(arch_buffer, tools_name);
        char* start = arch_buffer;
        if (strncmp(start, "arch/", 5) == 0) {
            start += 5;
        }
        // replace any remaining '/' with '-'
        for(char* p = start; *p; p++) {
            if(*p == '/') {
                *p = '-';
            }
        }
        arch_name = start;
    }
    
    if (!output_dir) {
        output_dir = GetEnvOrDefault(ENV_DMF_DIR, DEFAULT_DMF_DIR);
    }
    
    // Ensure output directory exists
    if (!EnsureDirectory(output_dir)) {
        curl_global_cleanup();
        return 1;
    }
    
    if (g_package_dir) {
        if (DmfFs_MakeDirs(g_package_dir) != 0) {
            DMOD_LOG_ERROR("Failed to create package directory: %s\n", g_package_dir);
            curl_global_cleanup();
            return 1;
        }
    }

    // Get manifest path
    if (!manifest_path) {
        manifest_path = Dmod_GetEnv(ENV_MANIFEST);
        if (!manifest_path) {
            const char* dmf_dir = GetEnvOrDefault(ENV_DMF_DIR, DEFAULT_DMF_DIR);
            const char* dmfc_dir = GetEnvOrDefault(ENV_DMFC_DIR, DEFAULT_DMFC_DIR);
            
            char* found_manifest = FindManifest(dmf_dir, dmfc_dir);
            if (found_manifest) {
                manifest_path = found_manifest;
                DMOD_LOG_INFO("Using manifest: %s\n", manifest_path);
            } else {
                // Use default manifest URL from dmod-registry
                manifest_path = DEFAULT_MANIFEST_URL;
                DMOD_LOG_INFO("Using default manifest: %s\n", manifest_path);
            }
        }
    }
    
    int result = 0;
    
    // Handle dependencies file if provided
    if (dependencies_path) {
        DMOD_LOG_INFO("Loading dependencies from: %s\n", dependencies_path);
        
        // Initialize dependencies parser
        Dmod_DependenciesContext_t* dep_ctx = Dmod_Dependencies_Init(manifest_path, DownloadWithCurl, NULL);
        if (!dep_ctx) {
            DMOD_LOG_ERROR("Error: Failed to initialize dependencies parser\n");
            curl_global_cleanup();
            return 1;
        }
        
        // Parse dependencies file
        bool dep_parse_success = false;
        if (strncmp(dependencies_path, "http://", 7) == 0 || 
            strncmp(dependencies_path, "https://", 8) == 0) {
            dep_parse_success = Dmod_Dependencies_ParseUrl(dep_ctx, dependencies_path);
        } else {
            dep_parse_success = Dmod_Dependencies_ParseFile(dep_ctx, dependencies_path);
        }
        
        if (!dep_parse_success) {
            DMOD_LOG_ERROR("Error: Failed to parse dependencies: %s\n", 
                    Dmod_Dependencies_GetError(dep_ctx));
            Dmod_Dependencies_Free(dep_ctx);
            curl_global_cleanup();
            return 1;
        }
        
        size_t dep_count = Dmod_Dependencies_GetEntryCount(dep_ctx);
        DMOD_LOG_INFO("Dependencies loaded with %zu modules\n", dep_count);
        
        // Initialize installation counts
        InstallationCounts_t counts = {0, 0};
        
        // Shared public-manifest fallback context: lazily initialised on first miss,
        // then reused for subsequent entries so each module is always tried against its
        // own primary manifest first and the public manifest second.
        Dmod_ManifestContext_t* dep_fallback_ctx = NULL;
        
        for (size_t i = 0; i < dep_count; i++) {
            if (!Dmod_Dependencies_GetEntry(dep_ctx, i, &ws->dep_entry)) {
                DMOD_LOG_ERROR("Error: Failed to get dependency entry %zu\n", i);
                counts.failed_count++;
                continue;
            }
            
            DMOD_LOG_INFO("\n[%zu/%zu] Downloading %s: %s%s%s\n", 
                   i + 1, dep_count,
                   ws->dep_entry.builtin ? "library of the system" : "module",
                   ws->dep_entry.name,
                   ws->dep_entry.version[0] ? "@" : "",
                   ws->dep_entry.version[0] ? ws->dep_entry.version : "");
            if (ws->dep_entry.builtin && !g_builtin_dir) {
                InstallBuiltin(&ws->dep_entry, NULL, tools_name, arch_name, cpu_name, cpu_family, &counts);
                continue;
            }
            DMOD_LOG_INFO("  Using manifest: %s\n", ws->dep_entry.manifest);
            
            // Initialize manifest parser for this module
            Dmod_ManifestContext_t* man_ctx = Dmod_Manifest_Init(tools_name, arch_name, cpu_name, cpu_family, DownloadWithCurl, NULL);
            if (!man_ctx) {
                DMOD_LOG_ERROR("  Error: Failed to initialize manifest parser\n");
                counts.failed_count++;
                continue;
            }
            
            // Parse manifest
            bool man_parse_success = false;
            if (strncmp(ws->dep_entry.manifest, "http://", 7) == 0 || 
                strncmp(ws->dep_entry.manifest, "https://", 8) == 0) {
                man_parse_success = Dmod_Manifest_ParseUrl(man_ctx, ws->dep_entry.manifest);
            } else {
                man_parse_success = Dmod_Manifest_ParseFile(man_ctx, ws->dep_entry.manifest);
            }
            
            if (!man_parse_success) {
                DMOD_LOG_ERROR("  Error: Failed to parse manifest: %s\n", 
                        Dmod_Manifest_GetError(man_ctx));
                Dmod_Manifest_Free(man_ctx);
                counts.failed_count++;
                continue;
            }
            
            // Select context: try primary manifest first; fall back to public manifest if needed.
            // dep_fallback_ctx is shared across loop iterations – parsed only once.
            Dmod_ManifestContext_t* active_ctx = GetContextForModule(
                man_ctx, &dep_fallback_ctx, ws->dep_entry.manifest, ws->dep_entry.name,
                ws->dep_entry.version[0] ? ws->dep_entry.version : NULL,
                tools_name, arch_name, cpu_name, cpu_family, no_fallback);
            if (!active_ctx) {
                Dmod_Manifest_Free(man_ctx);
                counts.failed_count++;
                continue;
            }

            if (ws->dep_entry.builtin) {
                if (InstallBuiltin(&ws->dep_entry, active_ctx, tools_name, arch_name, cpu_name, cpu_family, &counts) != 0) {
                    counts.failed_count++;
                }
                Dmod_Manifest_Free(man_ctx);
                continue;
            }
            
            // Download the module (with dependencies)
            int download_result = DownloadModule(
                ws->dep_entry.name,
                ws->dep_entry.version[0] ? ws->dep_entry.version : NULL,
                active_ctx,
                output_dir,
                tools_name,
                arch_name,
                cpu_name,
                cpu_family,
                preferred_type,
                true,  // download dependencies
                manifest_path,
                ignore_missing,
                skip_dmod_ver_check,
                mini_mode,
                auto_accept_license,
                &counts,
                ws->dep_entry.screen[0] ? ws->dep_entry.screen : screen
            );
            
            Dmod_Manifest_Free(man_ctx);
            
            if (download_result != 0) {
                counts.failed_count++;
            } else if (ws->dep_entry.config[0] != '\0') {
                // If module specifies a configuration file, copy it to the directory
                // resolved from --config-map (by tag) or --config-dir (default)
                const char* dest_dir = ResolveConfigDestDir(ws->dep_entry.tag[0] ? ws->dep_entry.tag : NULL, config_dir);
                if (dest_dir) {
                    DMOD_LOG_INFO("  Configuration file specified: %s\n", ws->dep_entry.config);
                    const char* custom_dest = (ws->dep_entry.config_dest[0] != '\0') ? ws->dep_entry.config_dest : NULL;
                    if (!CopyConfigurationFile(ws->dep_entry.name, ws->dep_entry.config, output_dir, dest_dir, custom_dest)) {
                        DMOD_LOG_WARN("  Failed to copy configuration file (module was installed successfully)\n");
                    }
                }
            }
        }
        
        if (dep_fallback_ctx) Dmod_Manifest_Free(dep_fallback_ctx);
        
        // Print installation summary
        Dmod_Printf("\n");
        Dmod_Printf("=== Installation Summary ===\n");
        Dmod_Printf("Successfully installed: %d package%s\n", 
                   counts.success_count, counts.success_count == 1 ? "" : "s");
        if (counts.failed_count > 0) {
            Dmod_Printf("Failed: %d package%s\n", 
                       counts.failed_count, counts.failed_count == 1 ? "" : "s");
        }
        Dmod_Printf("\n");
        
        Dmod_Dependencies_Free(dep_ctx);
        
        result = (counts.failed_count > 0) ? 1 : 0;
    }
    // Handle single module download
    else {
        // Parse module specification
        char module_name[DMOD_MANIFEST_MAX_NAME_LEN];
        char module_version[DMOD_MANIFEST_MAX_VERSION_LEN] = {0};
        
        const char* at_sign = strchr(module_spec, '@');
        if (at_sign) {
            size_t name_len = at_sign - module_spec;
            if (name_len >= sizeof(module_name)) {
                DMOD_LOG_ERROR("Error: Module name too long\n");
                curl_global_cleanup();
                return 1;
            }
            strncpy(module_name, module_spec, name_len);
            module_name[name_len] = '\0';
            strncpy(module_version, at_sign + 1, sizeof(module_version) - 1);
        } else {
            strncpy(module_name, module_spec, sizeof(module_name) - 1);
            module_name[sizeof(module_name) - 1] = '\0';
        }
        
        // Initialize manifest parser
        Dmod_ManifestContext_t* ctx = Dmod_Manifest_Init(tools_name, arch_name, cpu_name, cpu_family, DownloadWithCurl, NULL);
        if (!ctx) {
            DMOD_LOG_ERROR("Error: Failed to initialize manifest parser\n");
            curl_global_cleanup();
            return 1;
        }
        
        // Parse manifest
        DMOD_LOG_INFO("Parsing manifest: %s\n", manifest_path);
        bool parse_success = false;
        
        if (strncmp(manifest_path, "http://", 7) == 0 || 
            strncmp(manifest_path, "https://", 8) == 0) {
            parse_success = Dmod_Manifest_ParseUrl(ctx, manifest_path);
        } else {
            parse_success = Dmod_Manifest_ParseFile(ctx, manifest_path);
        }
        
        if (!parse_success) {
            DMOD_LOG_ERROR("Error: Failed to parse manifest: %s\n", 
                    Dmod_Manifest_GetError(ctx));
            Dmod_Manifest_Free(ctx);
            curl_global_cleanup();
            return 1;
        }
        
        DMOD_LOG_INFO("Manifest loaded with %zu entries\n", Dmod_Manifest_GetEntryCount(ctx));
        
        // Select context: try the provided manifest first; fall back to public manifest if needed.
        Dmod_ManifestContext_t* fallback_ctx = NULL;
        Dmod_ManifestContext_t* active_ctx = GetContextForModule(
            ctx, &fallback_ctx, manifest_path, module_name,
            module_version[0] ? module_version : NULL,
            tools_name, arch_name, cpu_name, cpu_family, no_fallback);
        if (!active_ctx) {
            Dmod_Manifest_Free(ctx);
            if (fallback_ctx) Dmod_Manifest_Free(fallback_ctx);
            curl_global_cleanup();
            return 1;
        }
        
        // Initialize installation counts
        InstallationCounts_t counts = {0, 0};
        
        // Download the module (with or without dependencies based on flag)
        result = DownloadModule(
            module_name,
            module_version[0] ? module_version : NULL,
            active_ctx,
            output_dir,
            tools_name,
            arch_name,
            cpu_name,
            cpu_family,
            preferred_type,
            !no_dependencies,  // download dependencies unless --no-dependencies is set
            manifest_path,
            ignore_missing,
            skip_dmod_ver_check,
            mini_mode,
            auto_accept_license,
            &counts,
            screen
        );
        
        if (result != 0) {
            counts.failed_count++;
        } else if (config_file && config_dir) {
            // If configuration file is specified via command line, copy it
            DMOD_LOG_INFO("Configuration file specified: %s\n", config_file);
            if (!CopyConfigurationFile(module_name, config_file, output_dir, config_dir, config_dest_name)) {
                DMOD_LOG_WARN("Failed to copy configuration file (module was installed successfully)\n");
            }
        }
        
        // Print installation summary
        Dmod_Printf("\n");
        Dmod_Printf("=== Installation Summary ===\n");
        Dmod_Printf("Successfully installed: %d package%s\n", 
                   counts.success_count, counts.success_count == 1 ? "" : "s");
        if (counts.failed_count > 0) {
            Dmod_Printf("Failed: %d package%s\n", 
                       counts.failed_count, counts.failed_count == 1 ? "" : "s");
        }
        Dmod_Printf("\n");
        
        // Cleanup
        Dmod_Manifest_Free(ctx);
        if (fallback_ctx) Dmod_Manifest_Free(fallback_ctx);
    }
    
    if (!WriteBuiltinList()) {
        result = 1;
    }
    if (builtin_command) {
        Dmod_Printf("Libraries of the system: %zu (listed in %s/builtin.dmd)\n", g_builtin_record_count, g_builtin_dir);
        if (DmfFs_RemoveTree(ws->builtin_staging_dir) != 0) {
            DMOD_LOG_WARN("Failed to remove the temporary directory %s\n", ws->builtin_staging_dir);
        }
    }

    // Cleanup
    curl_global_cleanup();
    
    return result;
}

/**
 * @brief Frees the state of a run and sets it back to the initial one
 *
 * The library module stays loaded between the runs of the command (the tool of the host is run once): nothing of one run may be
 * left for the next one - neither the memory nor the options.
 */
static void ResetState(void)
{
    Dmod_Free(g_user_variables);
    g_user_variables = NULL;
    g_user_variable_count = 0;

    Dmod_Free(g_config_map_entries);
    g_config_map_entries = NULL;
    g_config_map_count = 0;

    Dmod_Free(g_builtin_records);
    g_builtin_records = NULL;
    g_builtin_record_count = 0;

    Dmod_Free(g_module_visit_entries);
    g_module_visit_entries = NULL;
    g_module_visit_count = 0;
    g_module_visit_capacity = 0;

    Dmod_Free(g_view_selections);
    g_view_selections = NULL;
    g_view_selection_count = 0;

    Dmod_Free(g_cache_dir);
    g_cache_dir = NULL;
    g_cache_enabled = true;

    g_views_dir = NULL;
    g_icons_dir = NULL;
    g_screen = NULL;
    g_license_dir = NULL;
    g_package_dir = NULL;
    g_builtin_dir = NULL;
}

/**
 * @brief The command (the main() of the tool)
 */
#if DMOD_MODULE_EN == ON
dmod_libdmfget_api_declaration(1.0, int, _main, (int argc, char* argv[]))
#else
int DmfGet_Main(int argc, char* argv[])
#endif
{
    ResetState();
    int result = RunCommand(argc, argv);
    ResetState();
    return result;
}

#if DMOD_MODULE_EN == ON
/* A library module has to have them; the library keeps nothing between the calls of DmfGet_Main(), so there is nothing to do */
int dmod_init(const Dmod_Config_t* Config)
{
    (void)Config;
    return 0;
}

int dmod_deinit(void)
{
    return 0;
}
#endif
