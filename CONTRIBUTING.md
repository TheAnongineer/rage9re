# Contributing to rage9re

Thank you for improving rage9re. Keep changes focused, reviewable, and supported by evidence from
source code, package metadata, or reproducible runtime behavior.

## Before you start

- Do not commit game executables, RPF/XVD archives, extracted proprietary assets, decryption keys,
  or machine-specific output.
- Do not add code whose only purpose is to bypass authentication, licensing, or access controls.
- Open an issue before a large architectural change, format parser rewrite, or public CLI change.
- By contributing, you agree that your contribution is licensed under GPL-3.0-only.

## C++ style

The project follows the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html)
with the following repository conventions:

- C++17, `.cc` implementation files, `.h` headers, and snake_case filenames.
- Project code lives below namespace `rage9re`; nested component namespaces are lower_case.
- Include project headers by repository-root path, such as `rage9re/core/common.h`.
- Use RAII for owned resources and `nullptr` over `NULL` or `0` for pointers.
- Prefer `const`, `constexpr`, fixed-width integer aliases, and `std::size_t` where width matters.
- Keep platform code behind explicit helpers instead of spreading Win32 calls through parsers.
- Document non-obvious binary layouts, offsets, ordering requirements, and compatibility behavior.
- Avoid `using namespace` directives. Use targeted `using` declarations or qualification.

The authoritative formatter configuration is `.clang-format`; it is based on Google style with
an 80-column target.

Install the expected formatter:

```powershell
python -m pip install clang-format==18.1.8
```

Format changed C++ files:

```powershell
.\scripts\format.ps1
```

Check formatting without modifying files:

```powershell
.\scripts\check-format.ps1
```

## Build and test

Build a clean release configuration:

```powershell
.\scripts\build.ps1 -Configuration Release -Fresh
```

Run registered tests:

```powershell
.\scripts\test.ps1
```

To enable the package-dependent integration tests, pass the game package directory at configure
time:

```powershell
.\scripts\build.ps1 -Configuration Release `
  -PackageDirectory "D:\Games\GTA VI"
.\scripts\test.ps1
```

## Pull requests

A pull request should:

1. Explain the user-visible or structural problem.
2. Describe the evidence for format or behavior changes.
3. Keep unrelated formatting and refactoring separate.
4. Build with warnings treated as errors.
5. Include or update tests where the behavior can be exercised without proprietary fixtures.
6. Update documentation for CLI, configuration, path, or compatibility changes.

Do not weaken warnings, tests, or validation merely to make a change pass.

