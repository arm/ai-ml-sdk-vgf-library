# VGF Library — Release Notes

---

## Unreleased

### Build, Packaging & Dependencies

- Enabled link-time optimization for Release binaries on all platforms when the toolchain supports it.
  Installed static libraries retain native code for applications built without LTO.

## Version 0.12.0 – *VGF 0.6.0 & Experimental Block-Scaled Tensors*

### Highlights

- Scenario templates now use graph paths relative to the output directory.
  Added `vgf_dump --scenario-base-dir` to override that directory; stdout
  retains filename-only graph paths unless a base directory is supplied.
- Added experimental block-scaled tensor metadata in the C, C++ and Python
  APIs, `vgf_dump` scenario templates and `vgf_updater`, with paired NumPy
  export of constant values and E8M0 scales through `vgf_dump --dump-constant`.
- Added `vgf_dump --scenario-template-no-placeholders` to omit tensor and buffer
  input/output file paths from scenario templates.
- Added a utility for mapping model-interface binding IDs to resource-table
  indices and deriving input/output resource ordinals.
- New files use VGF 0.6.0, with experimental external data-graph binary module
  markers and corresponding `vgf_dump` scenario-template entries.

### Breaking Changes

- The VGF core and utilities libraries now build without C++ run-time type
  information (RTTI). C++ callers must avoid `typeid` and casts that require
  dynamic type information on encoder and decoder objects returned by VGF
  factories.
- Changed C++ logging callbacks to nonthrowing function pointers with optional
  caller-owned context. Message strings and the C callback signature are
  unchanged. Exception-enabled applications can keep existing handlers through
  `vgfutils::logging` in `vgf-utils/logging.hpp`; the adapter drops messages whose
  callback throws. Null callbacks disable logging.
- Replaced throwing `MemoryMap` construction and offset access with checked
  `open()` and byte-range `view()` operations. The mapping owner is nonthrowing;
  VGF tools translate errors at their existing application boundaries.
- Changed resource `ExtraConfig` from a union to a table of optional metadata.
  The decoder still reads sampler metadata from older files.
- Removed support for directly constructing or subclassing the abstract Python
  encoder and decoder classes. Create instances with `CreateEncoder()` and the
  corresponding `Create*Decoder()` factory functions instead.

### Bug Fixes

- Fixed `vgf_updater` to preserve GLSL and HLSL shader placeholders when
  upgrading files.
- Fixed `vgf_dump --scenario-template` to generate shader placeholders only
  for compute modules without embedded code.
- Fixed VGF encoding reporting success when writing an empty constant section
  fails.
- Report NumPy output write failures, including buffered writes that fail when
  closing the file, instead of silently leaving incomplete output files.

### Build, Packaging & Dependencies

- **Breaking build change.** Source builds now require CMake 3.31 or later
  and Ninja 1.11 or later. Standalone documentation builds also require
  CMake 3.31 or later.
- Aligned CMake Python discovery with the interpreter running `scripts/build.py`
  to prevent build and test Python version mismatches.
- Windows® wheels no longer bundle `MSVCP140.dll`; they use the C++ runtime
  installed on the target system.
- Locked development and test dependencies with `uv.lock` in place of the
  requirements files.
- Added GCC code coverage reporting for native Linux C++ and Python unit-test
  builds.
- Added `vgf_updater` as a pip-installed command alongside `vgf_dump`.
- Reduced wheel build work to the Python extension and packaged native payload,
  reusing native libraries and tools within each platform/build configuration
  while keeping binding objects separate per Python ABI.
- Raised the minimum supported Python version from 3.10 to 3.11.

## Version 0.11.0 – *VGF 0.5.0, Constant Bindings & Decoder Hardening*

### Build, Packaging & Developer Experience

- Raised the minimum supported Python version for the pip package from 3.8 to
  3.10.
- Moved pip package builds from pip_package to the repository root and made them
  compile the VGF C/C++ library and `vgfpy` Python extension automatically.
- Updated vgf_dump and vgf_updater `--version` output to report the package
  version and include git revision and dependency revision information
- Added support for Android™ devices using 16KiB pages.
- Added a complete `vgfpy` API reference with usage examples and generated
  binding signatures.

### Bug Fixes

- Fixed compiler PDB contention in standalone MSVC Debug builds with sccache.
  The toolchain already requested embedded debug information (`/Z7`), but CMake
  3.22 policy compatibility silently ignored
  `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT` and retained `/Zi`, causing C1041 errors
  despite the existing fix. Raising the minimum CMake version to 3.25 enables
  policy `CMP0141`, making the existing `/Z7` setting take effect and avoiding
  shared compiler PDB files.
- Hardened header decoding.
- Rejected misaligned section offsets in VGF 0.4.3 and newer during header
  decoding.
- Fixed `DataView` equality operator.
- Aligned VGF public version header to release component version.
- Fixed `vgf_dump` scenario templates to emit storage and uniform buffer sizes
  in bytes.

### Highlights

- Updated the VGF file format from 0.4.3 to 0.5.0.
- Added optional zero-copy alignment validation and move support to the
  `MemoryMap` utility.
- Added per-segment graph constant bindings to map SPIR-V™ graph constant IDs to
  VGF constant table entries.
- Added C++, C, and Python APIs for encoding and decoding explicit graph
  constant bindings.
- Preserved legacy segment constant lists as identity bindings for older VGF
  files and callers.

## Version 0.10.0 – *Resource Metadata & C API Expansion*

### Highlights

- Added a C encoder API.
- Added alias group support to VGF resources.
- Added sampler metadata support through the `ExtraConfig` union.
- Expanded module sections to accept GLSL and HLSL source code.
- Added explicit descriptor set indices with legacy fallback handling.
- Aligned VGF sections in 0.4.3 files.

### Build, Packaging & Developer Experience

- Split binary and documentation build flows.
- Updated dependencies, packaging, and build tooling.

### Bug Fixes

- Fixed `vgf_dump` scenario templates for storage buffers.
- Fixed tensor JSON output.
- Updated dynamic-shape Scenario JSON output to use `-1`.
- Hardened raw constant section handling.

## Version 0.9.0 – *Decoder Hardening & Build Updates*

### Highlights

- Added BF16 and FP8 (`fp8e4m3`, `fp8e5m2`) datatype support
- Expanded decoder validation paths for constant and header parsing.
- Added a decoder API fuzzer and aligned C/C++ decoder call semantics.
- Updated VGF header/constant decoder paths, including `parseConstantSection`
  and decoder-size handling.

### Build, Packaging & Developer Experience

- Added a CMake option to build the VGF shared library.
- Updated fuzzer build integration and disabled `vgf_fuzzer` by default.

### Bug Fixes

- Fixed `vgf_dump` scenario output to stop emitting the obsolete `frame_id`
  field.
- Fixed decoder API size handling mismatches across the C and C++ entry points.
- Fixed README `tooling-requirements` path references.

## Version 0.8.0 – *Updater & Tooling Update*

### Highlights

- Added the `vgf_updater` CLI (and accompanying documentations) to upgrade outdated
  VGF payloads safely, with fixes for uncaught exceptions when conversions
  fail.
- Decoder APIs across C++, C, and Python can now report whether an asset
  already matches the latest format revision so build systems can gate
  conversions.
- Expanded logging coverage plus parser/DataView cleanups improve diagnostics
  without impacting the runtime footprint.

### Build, Packaging & Developer Experience

- Modernized the pip package: switched to `pyproject.toml`, added the missing
  metadata, and fixed package naming/installation ordering issues that affected
  `--install`.
- Defaulted the build system to Ninja, refined the CMake packaging flow.
- Introduced `clang-tidy` configuration and streamlined cppcheck
  invocation/CLI integration (including build-script driven execution).

### Platform & Compliance

- Added Darwin targets for AArch64 to the pip packaging matrix.
- Refreshed SBOM data and adopted usage of `REUSE.toml`.

### Bug Fixes

- Fixed missing package version initialization, bad package names, and
  SDK-root `--install` packaging failures.
- Fixed non-zero exit handling in the pip package flow.
- Fixed constant-memory release after writing decoder output files.
- Fixed incorrect dependency versions in the SBOM data.

### Supported Platforms

The following platform combinations are supported:

- Linux - AArch64 and x86-64
- Windows® - x86-64
- Darwin - AArch64 (experimental)
- Android™ - AArch64 (experimental)

---

## Version 0.7.0 – *Initial Public Release*

## Purpose

A library for encoding/decoding **VGF files** that package SPIR-V modules,
constants, shaders and metadata.

## Features

### Core APIs

- **C++ Encoder API**: High-level API designed for easy integration into offline
  tooling for building VGF files
- **C++ Decoder API**: Lightweight, high-performance decoder designed for
  integration into performance-critical applications like game engines
- **C Decoder API**: C-compatible decoder interface for broader language
  compatibility
- **Python Bindings**: Python API support

### Memory Management & Performance

- **Zero Dynamic Allocation**: Decoder does not allocate any dynamic memory
  internally - you maintain full control by providing required memory
- **Memory-Mapped File Support**: Format supports mmap read operations to
  minimize copies and reduce peak memory requirements
- **Lightweight Design**: Optimized for high-performing programs with minimal
  overhead

### Tooling & Utilities

- **VGF Dump Tool (`vgf_dump`)**:
  - Converts VGF file contents to human-readable JSON format
  - Generates scenario file templates for use with the Scenario Runner tool

### File Format Support

The file format is versioned; the project aims to maintain backward compatibility with older VGF folder versions. File formats:

- **Version 0.4.0**: Added large model file support
- **Version 0.3.0**: Initial version

## Platform Support

The following platform combinations are supported:

- Linux - X86-64
- Windows® - X86-64

---
