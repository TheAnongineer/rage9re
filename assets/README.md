# Runtime assets

- `data` contains project-authored XML used for UI reconstruction, substitutions, and settings
  metadata. CMake copies this directory beside the built executable.
- `shaders` contains HLSL source compiled to SPIR-V during the build.

These are source assets, not extracted RPF payloads. Keep generated shader headers in the build
tree rather than committing them.

