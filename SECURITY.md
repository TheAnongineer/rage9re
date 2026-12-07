# Security Policy

## Supported versions

Only the latest source revision is supported. This project is pre-release software and does not
currently maintain security backports for older snapshots.

## Reporting a vulnerability

Do not open a public issue for vulnerabilities that could lead to memory corruption, arbitrary file
access, code execution, or disclosure of another user's data. Use the repository host's private
security-advisory feature and include:

- The affected revision or commit.
- Build configuration and Windows version.
- A minimal reproduction or malformed-input description.
- The expected and observed impact.
- Any proposed mitigation.

You should receive an acknowledgement within seven days. Please allow time for validation and a
coordinated fix before public disclosure.

## Scope

Reports about the upstream game, graphics drivers, Visual Studio, Vulkan, or DirectX Shader
Compiler should go to their respective vendors. Reports about files intentionally supplied by a
user's game package are in scope only when rage9re handles them unsafely.

