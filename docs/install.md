# Installing jspdlog

Every way to add jspdlog to a project.

## Which spdlog CMake uses

jspdlog uses your project's spdlog if it finds one. That is an `spdlog::spdlog` target that you added before jspdlog
with `add_subdirectory` or FetchContent, or an installed spdlog that `find_package` finds. Otherwise jspdlog fetches
spdlog at `JSPDLOG_SPDLOG_GIT_TAG`.

spdlog v2 has no release yet. To use it, add it yourself, or set `JSPDLOG_SPDLOG_GIT_TAG` to a commit of its `v2.x`
branch. CI tests commit `d24088deaa441a79267df8ae3dbc567fbe2a5e03`.

| CMake option             | Default        | Description                                                   |
| ------------------------ | -------------- | ------------------------------------------------------------- |
| `JSPDLOG_SPDLOG_GIT_TAG` | `v1.17.0`      | spdlog tag or commit to fetch when your project has none.     |
| `JSPDLOG_BUILD_TESTS`    | top-level only | Build the Catch2 tests.                                       |
| `JSPDLOG_BUILD_EXAMPLES` | top-level only | Build the programs in [example/](../example).                 |
| `JSPDLOG_INSTALL`        | top-level only | Generate install rules for the headers and the CMake package. |

The options for fuzzing and benchmarks are in [CONTRIBUTING.md](../CONTRIBUTING.md#build-options).

## vcpkg and Conan

jspdlog is not in the vcpkg registry or in ConanCenter yet. This repository has a vcpkg port and a Conan recipe, and CI
tests both on Linux and Windows. Both use the spdlog of the package manager, which is v1. Both give you the target
`jspdlog::jspdlog` through `find_package(jspdlog CONFIG REQUIRED)`.

**vcpkg.** The [port](../packaging/vcpkg/ports/jspdlog) downloads the release named in its `vcpkg.json`:

```sh
vcpkg install jspdlog --overlay-ports=packaging/vcpkg/ports
```

To build your own checkout instead, see [CONTRIBUTING.md](../CONTRIBUTING.md#vcpkg-port).

**Conan 2.** Create the package in your local cache. Then require `jspdlog/<version>`, using the version in
[conanfile.py](../conanfile.py). Your profile needs C++17 or newer.

```sh
conan create . --build=missing -s compiler.cppstd=17
```
