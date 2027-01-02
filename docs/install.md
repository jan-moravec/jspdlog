# Installing jspdlog

jspdlog needs C++17 with exceptions, and spdlog 1.12 or newer, or v2, with the {fmt} that it uses. With CMake, you need
version 3.16. CI builds and tests with GCC 11, 13 and 14, Clang 15, 18 and 23, AppleClang, and MSVC for x64 and x86.

## CMake

The [quick start](../README.md#quick-start) uses FetchContent, which pins a release. To use a change that is not
released yet, add a checkout of the main branch with `add_subdirectory(extern/jspdlog)`. After `cmake --install`, other
projects find jspdlog with `find_package(jspdlog CONFIG REQUIRED)`. In each case you link `jspdlog::jspdlog`.

jspdlog takes the spdlog that your project already has. That is an `spdlog::spdlog` target that you added before, or an
installed one that `find_package` finds. If there is none, it fetches the version in `JSPDLOG_SPDLOG_GIT_TAG`.

| CMake option             | Default        | Description                                                   |
| ------------------------ | -------------- | ------------------------------------------------------------- |
| `JSPDLOG_SPDLOG_GIT_TAG` | `v1.17.0`      | spdlog tag or commit to fetch when your project has none.     |
| `JSPDLOG_BUILD_TESTS`    | top-level only | Build the Catch2 tests.                                       |
| `JSPDLOG_BUILD_EXAMPLES` | top-level only | Build the programs in [example/](../example).                 |
| `JSPDLOG_INSTALL`        | top-level only | Generate install rules for the headers and the CMake package. |

[CONTRIBUTING.md](../CONTRIBUTING.md#build-options) lists the options for development.

spdlog v2 has no release yet. To use it, add it yourself, or set `JSPDLOG_SPDLOG_GIT_TAG` to a commit of its `v2.x`
branch. CI tests commit `d24088deaa441a79267df8ae3dbc567fbe2a5e03`.

## vcpkg and Conan

jspdlog is not in the vcpkg registry or in ConanCenter yet, but a checkout of this repository has a port and a recipe.
Both use the spdlog of the package manager, which is v1, and give you the same target through `find_package`.

With vcpkg, the [port](../packaging/vcpkg/ports/jspdlog) downloads the release that its `vcpkg.json` names:

```sh
vcpkg install jspdlog --overlay-ports=packaging/vcpkg/ports
```

With Conan 2, create the package in your local cache, and require `jspdlog/<version>` with the version in
[conanfile.py](../conanfile.py):

```sh
conan create . --build=missing -s compiler.cppstd=17
```

## Without a package manager

Copy [include/jspdlog](../include/jspdlog) into your project and make sure that the compiler finds spdlog. On MSVC,
compile with `/utf-8`, which {fmt} needs. The CMake target adds that option for you.

`factories.h`, `testing.h` and the other headers from spdlog's sinks need nothing more. The headers for JSON libraries
need the library, which you provide: nlohmann/json 3.10 or newer, RapidJSON, Boost.JSON 1.75 or newer, or glaze, which
also needs C++23.
