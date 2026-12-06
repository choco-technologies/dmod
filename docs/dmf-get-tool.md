# DMF-GET Tool Documentation

## Overview

The `dmf-get` tool is a package manager for DMOD (Dynamic Modules) that enables downloading and managing DMF packages from manifest files. It was designed to support the DMOD ecosystem by providing a simple, flexible way to distribute and install modules.

## Architecture

The implementation consists of three main components:

### 1. Manifest Parser Library (`libdmod_manifest`)

A standalone static library that handles parsing of `.dmm` (DMOD Manifest) files.

**Location**: `lib/dmod_manifest/`

**Key Features**:
- Parses manifest files from strings, files, or URLs
- Supports comments (`#`) and blank lines
- Handles module entries with optional versions (`module@version url`)
- Processes `$include` directives for recursive manifest inclusion
- Variable substitution for `<tools_name>` and `<arch_name>`
- Pluggable download function via function pointer
- Clean, documented C API

**Design Decisions**:
- Made as a static library for reusability in other projects
- Download function is passed as a function pointer to allow easy replacement
- Uses linked list for storing entries (simple, no memory fragmentation)
- Comprehensive error reporting via `Dmod_Manifest_GetError()`

### 2. Dependencies Parser Library (`libdmod_dependencies`)

A standalone static library that handles parsing of `.dmd` (DMOD Dependencies) files.

**Location**: `lib/dmod_dependencies/`

**Key Features**:
- Parses dependency lists with version constraints
- Supports `$include` and `$from` directives
- Version constraint matching
- Clean, documented C API

### 3. Resource Parser Library (`libdmod_resource`)

A standalone static library that handles parsing of `.dmr` (DMOD Resource) files.

**Location**: `lib/dmod_resource/`

**Key Features**:
- Parses resource installation mappings
- Environment variable substitution (`${VAR}`)
- Special variables: `${destination}`, `${module}`
- Path validation for security
- Clean, documented C API

### 4. DMF-GET Command-Line Tool

The user-facing tool that uses the manifest library to download packages.

**Location**: `tools/system/dmf-get/`

**Key Features**:
- Download modules by name and optional version
- Support for HTTP/HTTPS downloads via libcurl
- Environment variable configuration
- Command-line argument parsing
- Automatic directory creation
- Best-match version selection
- Resource installation from DMR files
- Mini mode for minimal installations

## Implementation Details

### Manifest Format

The manifest format supports:

```dmm
# Comments start with #
module_name@version url
module_name url
$include url_to_another_manifest
```

### Variable Substitution

Two variables are automatically substituted in URLs:

1. `<tools_name>` - Direct replacement from config (e.g., `arch/armv7/cortex-m7`)
2. `<arch_name>` - Derived from tools_name:
   - Removes `arch/` prefix if present
   - Replaces `/` with `-`
   - Example: `arch/armv7/cortex-m7` → `armv7-cortex-m7`

### Environment Variables

- `DMOD_TOOLS_NAME` - Tools name for variable substitution
- `DMOD_DMF_DIR` - Default output directory for DMF files
- `DMOD_DMFC_DIR` - Default output directory for DMFC files
- `DMOD_MANIFEST` - Default manifest path or URL
- `DMOD_AUTH_HEADER` - Same as `--auth-header` (the option overrides it)
- `DMOD_LICENSE_DIR` - Default base directory for license resources (overridden by `--license-dir`)
- `DMOD_PACKAGE_DIR` - Default root for package resources and metadata (overridden by `--package-dir`)
- `DMOD_VIEWS_DIR` - Default views directory (same as `--views-dir`)
- `DMOD_ICONS_DIR` - Default icons directory (same as `--icons-dir`)

### Version Matching

When searching for a module:
1. Exact version match is preferred
2. If no exact match, returns first available version
3. If no version specified, returns first entry for that module

## Testing

### Unit Tests (20 tests)

Location: `tests/lib/tests_dmod_manifest.cpp`

Coverage:
- Initialization with/without tools name
- Empty manifest and comments-only
- Simple and versioned entries
- Multiple entries parsing
- Variable substitution (tools_name, arch_name, both)
- Include directive (success and failure)
- Entry finding (by name, by version, not found)
- Error handling (null content, out of bounds, invalid lines)

All tests use Google Test framework and pass successfully.

### Integration Tests (5 tests)

Location: `tests/integration/test_dmf_get.sh`

Coverage:
- Help output
- Version output
- Manifest parsing
- Missing module detection
- Variable substitution in manifest

All tests pass successfully.

### CI Integration

Added to `.github/workflows/ci.yml`:
- Install libcurl-dev dependency
- Run manifest library unit tests
- Run dmf-get integration tests

## Dependencies

### Build Dependencies
- CMake 3.18+
- C compiler (GCC/Clang compatible)
- libcurl development package (`libcurl4-openssl-dev`)

### Runtime Dependencies
- libcurl (for HTTP/HTTPS downloads)

## Usage Examples

```bash
# Basic download
dmf-get mymodule

# Same as above, using 'install' subcommand (compatible with other package managers)
dmf-get install mymodule

# Specific version
dmf-get mymodule@1.0

# Custom manifest
dmf-get -m https://registry.example.com/manifest.dmm mymodule

# Custom output directory
dmf-get -o /custom/path mymodule

# With tools name for substitution
dmf-get -t arch/armv7/cortex-m7 mymodule

# Mini mode - install only DMF/DMFC files (skip docs, examples, etc.)
dmf-get --mini mymodule

# Download from dependencies file
dmf-get -d project-deps.dmd

# Mini mode with dependencies file
dmf-get --mini -d project-deps.dmd
```

## Resource Installation (DMR Files)

### Overview

When a module package (zip file) contains a `.dmr` (DMOD Resource File), `dmf-get` automatically processes it to install additional resources like documentation, headers, examples, and licenses.

### DMR File Detection

When extracting a zip package, `dmf-get` looks for `<module_name>.dmr` in the root of the zip. If found, it:
1. Parses the resource mappings
2. Substitutes environment variables
3. Installs each resource to its specified destination

### Resource Mapping Format

DMR files use the format: `key=source_path => destination_path`

Example `mymodule.dmr`:
```dmr
# Main module file
dmf=./mymodule.dmf => ${DMOD_DMF_DIR}/${module}.dmf

# Documentation
docs=./docs => ${destination}/${module}/docs

# Headers
inc=./include => ${destination}/${module}/include

# Static library
lib=./lib/libmymodule.a => ${destination}/${module}/lib/libmymodule.a

# License
license=./LICENSE => ${destination}/${module}/LICENSE
```

### Variable Substitution

Three special variables are available:
- `${destination}` - Installation destination (from `-o` flag or `DMOD_DMF_DIR`)
- `${module}` - Module name being installed
- `${DMOD_DMF_DIR}` - DMF directory from environment
- `${icons_dir}` - The icons directory, shared by all the modules: `--icons-dir`, `DMOD_ICONS_DIR` or `<output dir>/icons` (`<package dir>/icons` with `--package-dir`); an `icon` entry with `[variant=NAME]` gets `<icons dir>/NAME` (see [DMR File Format](dmr-file-format.md#icons))
- `${views_dir}` - The module's own views directory: `<views base>/<module>`, where the base is `--views-dir`, `DMOD_VIEWS_DIR` or `<output dir>/views` (e.g. `$DMOD_DMF_DIR/views/<module>`)

Any environment variable can also be used: `${HOME}`, `${USER}`, etc.

### Installation Modes

#### Full Installation (Default)

All resources from the DMR file are installed:

```bash
dmf-get mymodule
```

Installs:
- DMF/DMFC files
- Documentation
- Headers
- Static libraries
- Examples
- Licenses
- All other resources

#### Mini Installation

Module files and runtime views are installed (skips docs, headers, etc.). Licenses are also installed when `--license-dir` or `DMOD_LICENSE_DIR` is set:

```bash
dmf-get --mini mymodule
```

Installs:
- DMF/DMFC files
- Views
- Licenses, when a license directory is specified

Use mini mode for:
- Production deployments
- Saving disk space
- Faster installation
- Containerized environments

### Security

DMR path validation:
- Rejects paths with shell metacharacters (quotes, semicolons, pipes, etc.)
- Prevents command injection attacks
- Blocks unsafe path patterns

For more details, see [DMR File Format](dmr-file-format.md) documentation.

## Command-Line Options

### Module Specification

```bash
dmf-get [options] [install] <module_name>[@version]
```

- `module_name` - Name of the module to download
- `@version` - Optional version specification
  - Exact: `@1.0`
  - Range: `@>=1.0`, `@<=2.0`, `@>=1.0<=2.0`

### Options

#### Input Options

- `-d, --dependencies <path>` - Path or URL to dependencies (.dmd) file
- `-m, --manifest <path>` - Path or URL to manifest file (default: searches common locations)

#### Output Options

- `-o, --output-dir <path>` - Output directory for downloaded modules (default: `./dmf` or `DMOD_DMF_DIR`)

#### Package Directory

- `--package-dir <path>` - Use a separate root for installed package resources, unpacked package directories and `.dmd`/`.dmr` metadata. Defaults to the non-empty `DMOD_PACKAGE_DIR` environment variable; the command-line option takes precedence. Without either setting, the existing combined layout is preserved.
- `.dmf` and `.dmfc` binaries stay directly in `--output-dir` / `DMOD_DMF_DIR`. Binary resources from `.dmr` are installed there by source filename. Non-binary `.dmr` resources resolve `${destination}` against the package root. Packages without `.dmr` keep their complete structure under `<package-dir>/<module>`.
- Dependencies use the same package root. Configuration copying (`--config`, `--config-dir`, `--config-map`) reads resources from that root, including custom paths declared in the retained `.dmr` file.
- Default views move to `<package-dir>/views/<module>`. Explicit `--views-dir` / `DMOD_VIEWS_DIR` and `--license-dir` / `DMOD_LICENSE_DIR` retain their precedence. Other explicit destinations declared by `.dmr` remain in effect.
- Relative paths are resolved from the working directory; missing parent directories are created. ZIP downloads are staged in the package root and removed after extraction; `.dmp` archives are stored there. Temporary ZIP extraction and the download cache keep their existing locations.
- `--mini` keeps its existing resource filtering, while `.dmd`/`.dmr` metadata stays in the package root. The dedicated `headers`, `docs` and `lib` commands keep their existing output paths.
- Use a package root outside the module output directory to keep the latter limited to `.dmf`/`.dmfc` files. Existing files from earlier installations are not moved or deleted.

```bash
dmf-get -o ./dmf --package-dir ./packages mymodule
DMOD_PACKAGE_DIR=./packages dmf-get -o ./dmf -d dependencies.dmd

# Separate module binaries, package resources and licenses
dmf-get -o ./dmf --package-dir ./packages --license-dir ./licenses -y mymodule
```

#### License Options

- `--license-dir <path>` - Install resources whose `.dmr` key is `license` under `<path>/<module>/<source-name>`, overriding their declared destination. Paths may be absolute or relative to the current working directory. Each module (including dependencies) gets its own directory; source filenames are preserved. Directory resources are copied recursively, and reinstalling updates their contents without adding another directory level.
- Defaults to `DMOD_LICENSE_DIR` when set and non-empty; the command-line option takes precedence. With neither set, the original `.dmr` destinations are used.
- When a license directory is specified, licenses are also installed with `--mini`. License acceptance still requires confirmation or `-y`. Packages without a `.dmr` license entry keep their existing behavior.

```bash
# Install modules into ./dmf and collect their licenses separately
dmf-get --license-dir ./licenses -o ./dmf mymodule

# Collect licenses while skipping documentation, headers and examples
dmf-get --mini --license-dir ./licenses -y -d dependencies.dmd
```

#### Libraries of the System

- `--builtin-dir <path>` - Install the libraries of the system (`@builtin` entries of the `.dmd` files, see [DMD File Format](dmd-file-format.md)) met while installing: the `lib` resource to `<path>/<module>/lib` and the headers to `<path>/<module>/include`; they are listed in `<path>/builtin.dmd` (default: `DMOD_BUILTIN_DIR`). Without it such entries are reported and skipped - a library of the system is linked into the binary that loads the modules, not installed next to them.
- `builtin <module> | -d <file>` (command) - Resolve the whole dependency tree and install **only** the libraries of the system it needs, to `-o` (default: `DMOD_BUILTIN_DIR`, otherwise `$DMOD_DMF_DIR/builtin`). The modules are unpacked to a temporary directory only to read their `.dmd` files and removed afterwards; licenses of modules are not asked for and no configuration is copied. This is what `dmod_link_builtin(... DEPENDENCIES ...)` runs.

```bash
# the libraries of the system that the firmware has to link for the modules of flash.dmd
dmf-get builtin -d flash.dmd -t arch/xtensa/esp32s3 --cpu-family esp32s3 -o build/builtin
cat build/builtin/builtin.dmd
```

#### Icons Options

- `--icons-dir <path>` - Directory of the icons of the installed modules (default: `DMOD_ICONS_DIR`, otherwise `icons` inside the package root when configured, or the output directory, e.g. `$DMOD_DMF_DIR/icons`). The icon of a module is `<path>/<module>.dmvi` and a variant of it (e.g. a size) `<path>/<variant>/<module>.dmvi`; `--screen` chooses the icon made for a screen when the package has one. The `icon` resource is installed also with `--mini`.
- `icon <module>` (command) - Install only the icons of a module (the package is downloaded, the module is not installed), to `-o`, `--icons-dir`, `DMOD_ICONS_DIR` or `$DMOD_DMF_DIR/icons`. Fails when the module has no icon.

```bash
dmf-get icon dmell -o ./icons --screen epaper-240x320   # ./icons/dmell.dmvi, ./icons/small/dmell.dmvi ...
```

#### Views Options

- `--views-dir <path>` - Directory where views (`.dmv`) of the installed applications are placed (default: `DMOD_VIEWS_DIR`, otherwise `views` inside the package root when configured, or the output directory, e.g. `$DMOD_DMF_DIR/views`). Every module gets its own subdirectory `<path>/<module>`, which is what `${views_dir}` resolves to in `.dmr` files (e.g. `views=./views => ${views_dir}`), so views of different modules never overwrite each other. The contents of the `views` directory are copied into it (a reinstall overwrites them). The `views` resource is installed also with `--mini`.

#### Configuration Options

- `-t, --tools-name <name>` - Tools name for variable substitution (e.g., `arch/armv7/cortex-m7`)
- `-a, --arch-name <name>` - Architecture name for variable substitution (e.g., `armv7-cortex-m7`)
- `--cpu-name <name>` - CPU name for variable substitution (e.g., `stm32f746ngh6`)
- `--cpu-family <name>` - CPU family for variable substitution (e.g., `stm32f7`)
- `--type <dmf|dmfc>` - Prefer dmf or dmfc file type (default: `dmfc`, falls back to `dmf` when the package has no `.dmfc`). Only the selected file type is installed.

#### Installation Options

- `--mini` - Install module files and views; also install licenses when `--license-dir` or `DMOD_LICENSE_DIR` is set (skip docs, headers, examples, etc.)
- `--no-dependencies` - Don't download module dependencies
- `--ignore-missing` - Ignore missing dependencies and continue
- `--skip-arch-check` - Skip architecture compatibility check
- `--skip-dmod-ver-check` - Skip DMOD version compatibility check
- `--auth-header "<url-prefix> <Name: value>"` - Send an HTTP header (e.g. a token for a private registry or mirror) with the requests whose URL starts with `<url-prefix>`, and only with those: `--auth-header "http://192.168.0.5:3000 Authorization: token <token>"`. The prefix must start with `http://` or `https://`; `https://host` does not cover `https://host.other.com`. Use the header `Authorization`, which libcurl does not forward to another host on a redirect. Prefer `DMOD_AUTH_HEADER` over the option: the arguments of a process are visible to other users.

#### Information Options

- `-h, --help` - Show help message
- `-v, --version` - Show version information
- `--verbose` - Enable verbose logging

### Environment Variables

- `DMOD_TOOLS_NAME` - Default tools name (e.g., `arch/x86_64`)
- `DMOD_DMF_DIR` - Default DMF output directory
- `DMOD_DMFC_DIR` - Default DMFC output directory
- `DMOD_MANIFEST` - Default manifest path or URL
- `DMOD_LICENSE_DIR` - Default base directory for license resources (overridden by `--license-dir`)
- `DMOD_PACKAGE_DIR` - Default root for package resources and metadata (overridden by `--package-dir`)

### Examples

```bash
# Download latest version
dmf-get mymodule

# Download specific version
dmf-get mymodule@1.0

# Mini mode (only module files)
dmf-get --mini mymodule

# Custom manifest and output directory
dmf-get -m https://registry.example.com/manifest.dmm -o /opt/modules mymodule

# Architecture-specific download
dmf-get -a armv7-cortex-m7 mymodule

# CPU-specific download
dmf-get --cpu-name stm32f746ngh6 --cpu-family stm32f7 uart

# Download from dependencies file
dmf-get -d project-deps.dmd

# Mini mode with dependencies
dmf-get --mini -d project-deps.dmd

# Skip compatibility checks
dmf-get --skip-arch-check --skip-dmod-ver-check mymodule
```

## Future Enhancements

### Planned for Future Releases

1. **Dependency Resolution**
   - Parse module metadata from DMF files
   - Recursive dependency tree resolution
   - Circular dependency detection
   - Automatic download of dependencies

2. **Caching**
   - Local cache of downloaded modules
   - Version-based cache keys
   - Cache cleanup utilities

3. **Security**
   - Checksum verification
   - Digital signature support
   - Trust store for publishers

4. **User Experience**
   - Progress bars for downloads
   - Parallel downloads for dependencies
   - Better error messages with suggestions
   - Dry-run mode

5. **Archive Support**
   - Automatic extraction of .zip, .tar.gz files
   - Support for DMP packages

## Technical Notes

### Why Static Library?

The manifest parser is a static library because:
1. It might be useful in other tools (e.g., IDE plugins, CI tools)
2. It has no dependencies on DMOD's runtime (pure C, portable)
3. Easy to test in isolation
4. Can be used in both SYSTEM and MODULE builds

### Why Function Pointer for Downloads?

The download function is passed as a pointer to allow:
1. Easy testing (mock downloads in tests)
2. Future replacement (different HTTP libraries, custom protocols)
3. Network customization (proxies, authentication, retries)
4. No hard dependency on specific network library

### Security Considerations

Current implementation:
- Uses libcurl with SSL/TLS support
- 30-second timeout for downloads
- Follows redirects (limited)
- Basic error checking

Future improvements needed:
- Certificate verification settings
- Checksum/signature verification
- More robust error handling
- Rate limiting

## Development

### Building

```bash
# Configure for SYSTEM mode with tools enabled
cmake -DDMOD_MODE=DMOD_SYSTEM -DDMOD_BUILD_TOOLS=ON -B build -S .

# Build
cmake --build build/

# Run tests
./build/tests/tests_dmod_manifest
./tests/integration/test_dmf_get.sh build
```

### Adding New Features

1. Update `dmod_manifest.h` if adding library features
2. Implement in `dmod_manifest.c`
3. Add tests in `tests_dmod_manifest.cpp`
4. Update tool in `tools/system/dmf-get/main.c` if needed
5. Update integration tests
6. Update documentation

## Troubleshooting

### Common Issues

**Issue**: "Could NOT find CURL"
- Solution: Install libcurl-dev: `apt-get install libcurl4-openssl-dev`

**Issue**: "Module not found"
- Check manifest file is valid
- Verify module name and version
- Check environment variables

**Issue**: "Failed to download"
- Check network connectivity
- Verify URL is accessible
- Check firewall/proxy settings

## References

- DMOD Main README: `/README.md`
- Tool README: `/tools/system/dmf-get/README.md`
- Library Headers:
  - Manifest Parser: `/lib/dmod_manifest/dmod_manifest.h`
  - Dependencies Parser: `/lib/dmod_dependencies/dmod_dependencies.h`
  - Resource Parser: `/lib/dmod_resource/dmod_resource.h`
- File Format Documentation:
  - [DMR File Format](dmr-file-format.md) - Resource installation mappings
  - [DMD File Format](dmd-file-format.md) - Dependencies specification
  - [DMM File Format](dmm-file-format.md) - Module manifest format
- Integration Tests: `/tests/integration/test_dmf_get.sh`

## Selecting a screen variant

```bash
dmf-get install carhmi_view --screen 320x240
DMOD_SCREEN=480x272 dmf-get -d board.dmd
```

`--screen ID` overrides `DMOD_SCREEN`; an entry's `@screen` in `.dmd`
overrides both. The selected screen follows recursive dependencies; an entry
can override the inherited selection. The ID is an opaque, case-sensitive label:
`480x272`, `epaper` and `epaper-mono` are compared literally, without parsing
pixel dimensions. IDs contain 1..127 ASCII letters/digits, `_`, `.` or `-`,
starting with a letter/digit or `_`.

The package's `.dmr` declares available view bundles with `[screen=...]` and
an optional `[default=true]`. An explicit screen must match exactly. Without a
request, the default or sole variant is selected; ambiguous packages fail.
Code-only modules and legacy unqualified views retain their existing behavior.

One package and module binary serve every resolution. Only the chosen view
bundle is installed under the module's normal views directory. Reinstalling
another resolution replaces managed view assets, removing stale fonts/images.
Validation happens before installed files change, and conflicting selections
for one destination fail. The ZIP still contains and downloads all variants.
The feature also works with `--mini`, `--package-dir` and `--views-dir`.
