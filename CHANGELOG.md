# Changelog

All notable changes are documented here. The project follows [Keep a
Changelog](https://keepachangelog.com/en/1.1.0/) and intends to use semantic versioning once a
stable command-line and data-format surface exists.

## [Unreleased]

### Changed

- Restructured the project as the standalone `rage9re` open-source repository.
- Migrated the build from a batch script to CMake with explicit dependency-ordered targets.
- Renamed C++ sources and headers to snake_case `.cc` and `.h` files.
- Moved the implementation into namespace `rage9re` and canonicalized project includes.
- Replaced pragma-once headers with Google-style include guards.
- Moved runtime data and shaders into `assets` and the shader compiler into `third_party`.
- Rebranded user data, logs, CLI text, and the executable as `rage9re`.
- Added formatter, editor, Git, CI, contribution, security, and licensing documentation.

### Fixed

- Unified runtime asset lookup for build-tree and installed layouts.
- Fixed strict MSVC warnings that were hidden by the previous warning configuration.

