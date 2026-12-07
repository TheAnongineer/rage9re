# Third-party dependencies

These directories are vendored at known versions so the Windows build is reproducible without a
network fetch during configuration.

| Directory | Upstream | Version | License |
|---|---|---|---|
| `dxc` | [Microsoft DirectXShaderCompiler](https://github.com/microsoft/DirectXShaderCompiler) | 1.8.2407 | MIT, LLVM, and Microsoft redistribution terms |
| `vulkan_headers` | [Khronos Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | 1.3.280 | Apache-2.0 OR MIT |

Do not edit vendored files for project changes. Update a dependency by replacing the complete
directory from its upstream release and preserving all upstream license and notice files.

