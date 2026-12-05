# CMake Functions Reference

This document describes the CMake functions provided by DMOD for module development.

## Module Creation Functions

### `dmod_add_executable(moduleName version sources...)`

Creates a DMOD executable module.

**Parameters:**
- `moduleName` - Name of the module
- `version` - Module version (e.g., "1.0", "2.3.1")
- `sources...` - List of source files

**Example:**
```cmake
set(DMOD_MODULE_NAME        my_app)
set(DMOD_MODULE_VERSION     "1.0")
set(DMOD_AUTHOR_NAME        "John Doe")
set(DMOD_STACK_SIZE         2048)
set(DMOD_PRIORITY           0)

dmod_add_executable(${DMOD_MODULE_NAME} ${DMOD_MODULE_VERSION} 
    main.c
    app_logic.c
)
```

### `dmod_add_library(moduleName version sources...)`

Creates a DMOD library module.

**Parameters:**
- `moduleName` - Name of the module
- `version` - Module version (e.g., "1.0", "2.3.1")
- `sources...` - List of source files

**Example:**
```cmake
set(DMOD_MODULE_NAME        my_lib)
set(DMOD_MODULE_VERSION     "2.0")
set(DMOD_AUTHOR_NAME        "Jane Smith")

dmod_add_library(${DMOD_MODULE_NAME} ${DMOD_MODULE_VERSION} 
    library.c
    utils.c
)
```

If `DMOD_DMR_PATH` is set before calling `dmod_add_library`, a release package will be created in `build/packages/` after the build completes:

```
build/
└── packages/
      ├── my_lib/
      │     ├── my_lib.dmf
      │     └── LICENSE.md
      └── my_lib.zip
```

### `dmod_add_test(moduleName version sources...)`

Creates a DMOD test module.

The test runner `main()` is provided automatically by the framework — do **not**
define `main()` in your test sources.  Test steps are registered with the
`DMOD_TEST_STEP()` macro from `dmod_test.h` and are discovered and executed
automatically at runtime.

The exit code of the resulting binary equals the number of failed steps, making
it suitable for use in CI pipelines.

**Parameters:**
- `moduleName` - Name of the test module
- `version` - Module version (e.g., "1.0")
- `sources...` - List of test source files (must **not** define `main()`)

**Example:**
```cmake
set(DMOD_MODULE_NAME        my_module_tests)
set(DMOD_MODULE_VERSION     "1.0")
set(DMOD_AUTHOR_NAME        "Jane Smith")
set(DMOD_STACK_SIZE         2048)

dmod_add_test(${DMOD_MODULE_NAME} ${DMOD_MODULE_VERSION}
    test_feature_a.c
    test_feature_b.c
)
```

**Test source example:**
```c
#include "dmod_test.h"

/* Optional lifecycle hooks */
void dmod_test_setup(void)    { /* reset state */ }
void dmod_test_teardown(void) { /* cleanup    */ }

DMOD_TEST_STEP(addition_works)
{
    DMOD_TEST_EXPECT_EQ(1 + 1, 2);
}

DMOD_TEST_STEP(null_pointer_check)
{
    void* ptr = get_something();
    DMOD_TEST_EXPECT_NOT_NULL(ptr);
}
```

**Output example:**
```
=== DMOD Test Runner ===
[ RUN  ] addition_works
[  OK  ] addition_works
[ RUN  ] null_pointer_check
[  OK  ] null_pointer_check

=== Results: 2/2 passed ===
```

**Available assertion macros (from `dmod_test.h`):**

| Macro | Description |
|-------|-------------|
| `DMOD_TEST_EXPECT(cond)` | Fail if condition is false |
| `DMOD_TEST_EXPECT_TRUE(cond)` | Alias for `DMOD_TEST_EXPECT` |
| `DMOD_TEST_EXPECT_FALSE(cond)` | Fail if condition is true |
| `DMOD_TEST_EXPECT_EQ(a, b)` | Fail if `a != b` |
| `DMOD_TEST_EXPECT_NE(a, b)` | Fail if `a == b` |
| `DMOD_TEST_EXPECT_NULL(ptr)` | Fail if `ptr != NULL` |
| `DMOD_TEST_EXPECT_NOT_NULL(ptr)` | Fail if `ptr == NULL` |
| `DMOD_TEST_FAIL()` | Unconditionally fail |
| `DMOD_TEST_FAIL_MSG(msg, ...)` | Unconditionally fail with message |

## Dependency Management Functions

### `dmod_link_modules(targetName [PRIVATE|PUBLIC|INTERFACE] modules...)`

Downloads headers for external DMOD modules and links them to your target. This function uses the `dmf-get` tool to download module headers at CMake configuration time and automatically adds them to the target's include directories.

**Parameters:**
- `targetName` - Name of the target (must be created with `dmod_add_executable` or `dmod_add_library` first)
- `PRIVATE|PUBLIC|INTERFACE` - Optional visibility scope (default: PRIVATE if not specified)
  - `PRIVATE` - Headers available only to this target
  - `PUBLIC` - Headers available to this target and targets that link to it
  - `INTERFACE` - Headers available only to targets that link to this target
- `modules...` - List of module specifications with optional versions

**Module Specification Format:**
- `module_name` - Download the latest version of the module
- `module_name@version` - Download a specific version of the module (e.g., `dmlink@1.0`)

**Example:**
```cmake
# Create your module first
dmod_add_executable(${DMOD_MODULE_NAME} ${DMOD_MODULE_VERSION} 
    main.c
)

# Link external modules with default PRIVATE visibility
dmod_link_modules(${DMOD_MODULE_NAME}
    dmlink@1.0      # Specific version
    dmffs           # Latest version
)

# Or specify visibility scope explicitly
dmod_link_modules(${DMOD_MODULE_NAME}
    PUBLIC
        driver@2.3      # Public headers (available to dependents)
    PRIVATE
        internal_lib    # Private headers (only for this module)
)
```

**How It Works:**

1. **Finds dmf-get tool**: The function searches for the `dmf-get` executable in `${DMOD_TOOLS_BIN_DIR}` or system PATH
2. **Saves version requirements**: Creates a version requirements file (e.g., `<target_name>_version_requirements.txt`) containing all module version specifications
3. **Downloads headers**: For each module, it executes `dmf-get headers <module_spec> -o <output_dir>`
4. **Passes configuration**: Automatically passes `-t ${DMOD_TOOLS_NAME}` if defined and `-m ${DMOD_DMM_URL}` if defined
5. **Adds include directories**: The downloaded headers (located at `${DMOD_DMF_DIR}/<module_name>/inc`) are automatically added to the target's include directories with the specified visibility
6. **Integration with todmd**: When the module is built, the version requirements file is automatically passed to `todmd` when generating the `.dmd` dependencies file. This ensures that version constraints specified in `dmod_link_modules` are included in the generated `.dmd` file.

**Output Directory:**

Headers are downloaded to: `${DMOD_DMF_DIR}/inc/<module_name>/include/`

For example, for the `dmini` module, headers are located at: `${DMOD_DMF_DIR}/inc/dmini/include/dmini.h`

The include directory added to the target is: `${DMOD_DMF_DIR}/inc/<module_name>/include`, allowing you to use `#include <module_header.h>` directly.

By default, `DMOD_DMF_DIR` is set to `${CMAKE_BINARY_DIR}/dmf`.

**Requirements:**

- The `dmf-get` tool must be built and available (build with `-DDMOD_BUILD_TOOLS=ON`)
- A valid manifest file must be accessible (either specified via environment variables or using the default registry)
- The modules must exist in the configured registry

**Environment Variables (for dmf-get):**

The `dmf-get` tool (used internally) respects the following environment variables:
- `DMOD_MANIFEST` - Path or URL to the manifest file
- `DMOD_TOOLS_NAME` - Tools name for platform-specific modules
- `DMOD_INC_DIR` - Default include directory (overridden by the `-o` flag used by this function)

**CMake Variables:**

- `DMOD_DMF_DIR` - CMake variable controlling the base directory for downloaded headers (default: `${CMAKE_BINARY_DIR}/dmf`)
- `DMOD_TOOLS_BIN_DIR` - CMake variable specifying where to find the dmf-get tool
- `DMOD_TOOLS_NAME` - CMake variable for tools configuration name (e.g., "arch/x86_64"). If defined, passed to dmf-get via `-t` flag
- `DMOD_DMM_URL` - CMake variable for manifest URL. If defined, passed to dmf-get via `-m` flag

**Error Handling:**

- If `dmf-get` is not found, a warning is issued and the function returns without error
- If a module download fails, a warning is issued and the function continues with remaining modules
- The build continues even if some headers cannot be downloaded

**Notes:**

- This function should be called **after** `dmod_add_executable` or `dmod_add_library`
- Headers are downloaded during CMake configuration, not during build
- If you need to update headers, re-run CMake configuration
- The function only downloads headers (not the full module files)
- Visibility scopes work the same way as `target_include_directories`

### `dmod_link_builtin(targetName [PRIVATE|PUBLIC|INTERFACE] modules...)`

Downloads headers **and** a precompiled static library for "system modules" and statically links them into your target. Uses the `dmf-get` tool's `headers` and `lib` commands.

A "system module" (e.g. `dmlist`, `dmosi-posix`) is a DMOD module that is never turned into a loadable `.dmf` file - it is distributed as a static library (the `lib` resource in its `.dmr`, see [dmf-get Tool](dmf-get-tool.md) and [DMR File Format](dmr-file-format.md)) meant to be built directly into a system-side binary: the loader itself, `dmod-boot`, or host tools/tests.

**Parameters:**
- `targetName` - Name of the target to link into (must already exist)
- `PRIVATE|PUBLIC|INTERFACE` - Optional visibility scope (default: PRIVATE if not specified), same meaning as for `dmod_link_modules`
- `modules...` - List of module specifications with optional versions (`module_name` or `module_name@version`)

**Example:**
```cmake
add_executable(dmod_loader main.c)
target_link_libraries(dmod_loader dmod pthread)

dmod_link_builtin(dmod_loader
    dmlist
    dmosi-posix
)
```

**How It Works:**

1. Finds `dmf-get`, same as `dmod_link_modules`
2. For each module, runs `dmf-get headers <module_spec> -o ${DMOD_DMF_DIR}/inc` and adds the resulting `${DMOD_DMF_DIR}/inc/<module_name>/include` directory to the target's include directories
3. For each module, runs `dmf-get lib <module_spec> -o ${DMOD_DMF_DIR}/lib` to download the precompiled static library
4. Statically links `${DMOD_DMF_DIR}/lib/<module_name>/lib/lib<module_name_snake_case>.a` into `targetName` (hyphens in the module name are converted to underscores, e.g. `dmosi-posix` -> `libdmosi_posix.a`, matching the module's own `.dmr`/CMake target naming)

These libraries define their DMOD API functions in a way that always marks them as "used" to the compiler/linker, so simply linking the archive is enough to make their Built-in API available - no explicit symbol references are needed at the call site.

**Important:** do **not** use this for regular DMOD modules created with `dmod_add_executable`/`dmod_add_library` - those must always link other modules dynamically via `dmod_link_modules`, since DMOD modules are loaded/unloaded independently at runtime and statically linking a dependency into one defeats that. `dmod_link_builtin` is only for system-side binaries that are not themselves loaded as `.dmf` files. A module that needs a library of the system declares it with `dmod_require_builtin`.

#### The libraries the modules need: `DEPENDENCIES`

```cmake
dmod_link_builtin(targetName [PRIVATE|PUBLIC|INTERFACE]
    DEPENDENCIES file1.dmd [file2.dmd ...]
    [MANIFEST manifest.dmm]
)
```

The libraries are not named by the binary: they are the `@builtin` entries (see [DMD File Format](dmd-file-format.md)) that the modules of the given `.dmd` files and all their dependencies declare. A firmware passes the `.dmd` files of the modules it carries and links exactly what they need:

```cmake
dmod_link_builtin(firmware.elf PRIVATE
    DEPENDENCIES ${CMAKE_BINARY_DIR}/flash.dmd ${CMAKE_SOURCE_DIR}/ext.dmd
    MANIFEST ${MY_MANIFEST}
)
```

1. For each file, runs `dmf-get builtin -d <file> -o ${CMAKE_CURRENT_BINARY_DIR}/<targetName>_builtin` (with `-t`, `--cpu-name`, `--cpu-family` as above and `-m` from `MANIFEST`, otherwise `DMOD_DMM_URL`) when the project is configured
2. Reads the installed libraries from `<dir>/builtin.dmd` and links each one as above (`<dir>/<module>/lib/lib<module_snake_case>.a`, whole archive; `<dir>/<module>/include`)
3. Local `.dmd` files are added to `CMAKE_CONFIGURE_DEPENDS`: editing them configures the project again

A library that cannot be installed, or a `dmf-get` without the `builtin` command, is a configuration error: the binary would lack an API its modules need.

### `dmod_require_builtin(moduleTarget packages...)`

Declares the libraries of the system that a DMOD module needs: packages whose `lib` resource provides a Built-in API the module calls, which the binary loading the module has to link. Nothing is downloaded - the headers of the API are the module's business; the packages are written to the module's `.dmd` as `@builtin` entries (`todmd --builtin`), so that `dmf-get builtin` and `dmod_link_builtin(... DEPENDENCIES ...)` of the system that carries the module find them.

**Parameters:**
- `moduleTarget` - A module created with `dmod_add_library`/`dmod_add_executable` (may be called after it)
- `packages...` - `package` or `package@version`

**Example** - a port whose package carries the library of the system that the module calls (its own `lib` resource):
```cmake
dmod_add_library(dmespwifi_port ${DMOD_MODULE_VERSION} port.c)
dmod_require_builtin(dmespwifi_port dmespwifi_port@${DMOD_MODULE_VERSION})
# dmespwifi_port.dmd: "dmespwifi_port@0.1 @builtin"
```

## Tool Creation Functions

### `dmod_add_tool(toolName sources...)`

Creates a tool. The same call builds it in both modes:

- `DMOD_MODE=DMOD_SYSTEM`: an executable of the host, copied to the tools directory and installed to `bin`.
- `DMOD_MODE=DMOD_MODULE`: an application module that runs on dmodOS (`dmod_add_executable`). Describe it as any module, with
  the variables set before the call (`DMOD_AUTHOR_NAME`, `DMOD_STACK_SIZE`, `DMOD_PRIORITY`, `DMOD_DMR_PATH`, ...); the version
  is `DMOD_TOOL_VERSION` (default: the version of dmod). Link what it needs with `dmod_link_modules()`. A tool is built in this
  mode only when `tools/module/CMakeLists.txt` adds it (today `dmf-get`, which needs dmcurl and dmlibc).

**Parameters:**
- `toolName` - Name of the tool
- `sources...` - List of source files

**Example:**
```cmake
dmod_add_tool(my_tool
    main.c
    tool_logic.c
)
```

## Utility Functions

### `create_library_makefile(targetName)`

Creates a Makefile for building a static library target. This is automatically called for library targets and is used for Make-based builds. Also calls `dmod_set_current_allocator(targetName)` (see below).

### `dmod_set_current_allocator(targetName [allocatorName])`

Defines `DMOD_CURRENT_ALLOCATOR` for `targetName` as a private compile definition, defaulting `allocatorName` to `targetName` itself. `dmod_sal.h` requires `DMOD_CURRENT_ALLOCATOR` to be defined on the system side (no `DMOD_MODULE_NAME` to fall back on there) so that `Dmod_Malloc`/`Dmod_Realloc`/`Dmod_AlignedMalloc`/`Dmod_Free` can attribute allocations to their owner, the same way they already do for modules.

`create_library_makefile()` and `dmod_add_tool()` call this automatically, so any target built through them (system libraries such as `dmlist`/`dmvfs`/`dmheap`, or a tool created with `dmod_add_tool`) gets a correctly named allocator for free. Call it directly for any other raw `add_library`/`add_executable` target that includes `dmod_sal.h` on the system side:

```cmake
add_library(my_system_lib STATIC my_system_lib.c)
dmod_set_current_allocator(my_system_lib)
```

### `dmod_setup_external_module()`

Sets up DMOD libraries for external modules. Call this macro after `project()` in external module projects.

**Example:**
```cmake
cmake_minimum_required(VERSION 3.18)
project(my_external_module)

# Include DMOD paths
set(DMOD_DIR "/path/to/dmod")
include(${DMOD_DIR}/paths.cmake)

# Setup DMOD for external module
dmod_setup_external_module()

# Now you can use DMOD functions
dmod_add_executable(my_module "1.0"
    main.c
)
```

## Module Configuration Variables

The following variables should be set before calling `dmod_add_executable` or `dmod_add_library`:

### Required Variables

- `DMOD_MODULE_NAME` - Name of the module
- `DMOD_MODULE_VERSION` - Module version string
- `DMOD_AUTHOR_NAME` - Author name

### Optional Variables

- `DMOD_STACK_SIZE` - Stack size for the module (default: 1024)
- `DMOD_PRIORITY` - Module priority (default: 1)
- `DMOD_MANUAL_LOAD` - Manual load flag (default: OFF)
- `DMOD_MAL_IMPLS` - List of MAL (Module Abstraction Layer) interfaces implemented
- `DMOD_DIF_IMPLS` - List of DIF (Device Interface) implementations
- `DMOD_COMPRESSION_METHOD` - Compression method for DMFC files: "fastlz" (default) or "deflate" (~20 % smaller; the loader needs the `deflate` decoder, see `DMOD_USE_DMCOMP`)
- `DMOD_ICON_PATH` - Directory with the sources of the module's icon (see below). The module's own `.dmvi` icons are built into `DMOD_ICONS_DIR` (default: `<build>/icons`) by the target `dmod_icons_<module>`, which the module depends on, and the directory is passed to `mkdmrpkg` as `--icons-dir`, so the `.dmr` can use `${icons_dir}` (see [DMR File Format](dmr-file-format.md#icons)).
  - `<DMOD_ICON_PATH>/icon.<ext>` - the default icon (a PNG, JPEG, SVG ... - what the views' images may be), converted with `todmvi`
  - `<DMOD_ICON_PATH>/icon.<ext>.ini` - optional options of `todmvi` (`size=48x48`, `format`, `dither`, ...). Its `[sections]` are **variants** of the icon, each its own `.dmvi` (e.g. `[small]` `size=24x24`); a section named `icon` is the default icon, and the source without sections is the default icon
  - `<DMOD_ICON_PATH>/<screen>/icon.<ext>` - the icon of its own for a screen: a subdirectory named as the screen (the same ids as `DMOD_ASSETS_SCREENS`), with the same rules
  - Outputs: `<icons>/<module>.dmvi` (default), `<icons>/<variant>/<module>.dmvi`, `<icons>/<screen>/<module>.dmvi`, `<icons>/<variant>/<screen>/<module>.dmvi` - what the `origin` of the `icon` entries of the `.dmr` points to
- `DMOD_ASSETS_PATHS` - List of directories with the sources of a module's assets (views, images, fonts). When set, they are converted into `DMOD_VIEWS_DIR` (default: `<build>/views`) by the `dmod_assets` target, which the module depends on - with tools `dmf-get` downloads at configure time, only for the kinds of files found:
  - `*.dmvs` views - `todmv` - `<name>.dmv`;
  - images (`DMOD_IMAGE_EXTENSIONS`, default `png jpg jpeg jpe jfif bmp qoi gif tif tiff svg`) - `todmvi` with the `dmimg` decoder of each extension (`dmimg_png`, `dmimg_jpeg` for `.jpg`, ...; `DMOD_IMAGE_DECODERS` overrides the list) - `<name>.dmvi`, next to the views, so a view finds them by name. An optional `<image>.ini` next to an image (`logo.png.ini`) sets its conversion: `format` (`auto`, `rgb565`, `rgb565a8`, `argb8888`, `i8`, `a8`, `a4`), `size` (`WIDTHxHEIGHT`, scaled down to fit), `compression` (`fastlz`, `none`), `dither` (`on`/`off`), `blur` (pixels: a Gaussian blur of that standard deviation, after scaling), `crop` (`X,Y,W,H`: only that of it, after scaling and blurring - what a box shows), `radius` (pixels: its corners rounded after `crop`, transparent outside them - an image in a rounded box). Keys before any section apply to every output; each `[section]` is an output `<section>.dmvi` of its own (e.g. `[logo]` and `[logo-mask]` from one image).
  - fonts (`DMOD_FONT_EXTENSIONS`, default `ttf otf ttc`) - `todmvf` - `.dmvf`, next to the views. A font needs its `<font>.ini` (`Roboto-Regular.ttf.ini`), as a font is made for one pixel size: each `[section]` is an output `<section>.dmvf` with its `size` (pixel size, `4` ... `127`, required) and optional `chars` (codepoint ranges, e.g. `0x20-0x7E,0x104`; default: printable ASCII, Latin-1, Latin Extended-A) and `tracking` (letter spacing added to every advance, in pixels, e.g. `-2.4`, like CSS `letter-spacing`). A font without an `.ini` is left out with a warning.

  - pages (`*.html`) - `todmvs` (with `dmvs_html` and `dmvs_js`) lays the page out as a browser does and writes `<name>.dmvs` with the fonts and images it draws; they are converted as the rest. A directory of `DMOD_ASSETS_PATHS` that has pages is the pages': its other files are what they use, taken by the converter. Options in `<page>.ini` (all optional): `name` (the view's name, default the file's name), `root` (id of the element the view is made of, default the whole page), `size` (`WIDTHxHEIGHT` the page is laid out for, default the end of the screen's id - `epaper-240x320` is `240x320` - with `DMOD_ASSETS_SCREENS`), `depends` (files or directories outside the page's directory that it reads, separated by commas) and `map` (`FROM=TO`, `todmvs -m`, repeatable). `DMOD_ASSETS_PAGES` lists pages that are not in an asset directory (they are made for every screen). `DMOD_VIEWS_TOOLS_DIR` is a directory with `todmvs`, `dmvs_html` and `dmvs_js` (`.dmf`) built locally, instead of the downloaded ones. The pages are converted when CMake configures (the sources have to exist then): `dmod_convert_page(<page> OUTPUT_DIR <dir> [NAME <name>] [ROOT <id>] [SIZE <w>x<h>] [DEPENDS ...] [MAP <from>=<to>...] [QUIET] [CONVERTED <variable>])` does it for one page, for a project that has more to do with the view afterwards (make `<dir>` one of `DMOD_ASSETS_PATHS`).

  Two sources of one output name are a configuration error.

  The directory is passed to `mkdmrpkg` as `--views-dir`, so a `.dmr` can use `${views_dir}` to put the assets into the package, e.g. `views=./views => ${views_dir} [origin=${views_dir}]` (`dmf-get` installs them into a per-module directory). Other settings: `DMOD_VIEWS_TOOLS_NAME` (tools name used to fetch the tools, default `arch/x86_64`) and `DMOD_LOADER` (path to `dmod_loader`, which runs them; searched in the tools dir and `PATH` by default). `DMOD_FIXTURES_PATHS` is the old name of `DMOD_ASSETS_PATHS`: still read, with a warning, when `DMOD_ASSETS_PATHS` is not set.
- `DMOD_DMR_PATH` - Path to the `.dmr` resource file. When set, a release package is created in `build/packages/<moduleName>/` and zipped to `build/packages/<moduleName>.zip` after the build. Requires the `mkdmrpkg` tool (build with `-DDMOD_BUILD_TOOLS=ON`).

## See Also

- [DMF-GET Tool Documentation](dmf-get-tool.md) - Package manager for DMOD modules
- [Module Debugging](module-debugging.md) - Debugging DMOD modules
- [Memory Analysis](memory-analysis.md) - Analyzing module memory usage
