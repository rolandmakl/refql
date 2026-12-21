# Development environment

The Dockerfile installs SQLite development files alongside the pinned GCC
toolchain. Run `./dev image` once if upgrading an M0 image. Native builds
using the default backend need SQLite 3.37 or newer and its headers discoverable by CMake.
With `BUILD_TESTING=OFF`, the default build compiles
the driver, CRUD and query overloads. Linking `refql::sqlite_mapping` also builds
the schema generator and inspector.

Run `./dev test debug` for SQLite or `./dev postgres test debug` for both
backends with a disposable PostgreSQL 17.12 server. The PostgreSQL workflow
uses its own image and build tree. See [PostgreSQL setup](POSTGRES.md#build-and-test)
for CLion, CMake options and integration test configuration.

## Optional development tools

- [Executable examples](../examples/README.md) use `REFQL_BUILD_EXAMPLES=ON`.
- [Runtime and compile measurements](BENCHMARKS.md) use `REFQL_BUILD_BENCHMARKS=ON`.
- [Generated API documentation](API.md) uses `REFQL_BUILD_DOCS=ON`.

All three options default to OFF. The existing basic and maintenance tests
remain part of SQLite testing. `./dev tools-image` refreshes the separate
tools image used for benchmarks and Doxygen. It contains both development
libraries. The selected CMake configuration controls which backend is built.

## CLion

Use the local Docker toolchain with image `refql-dev:16.2`, Ninja and separate
CMake profiles in `build/clion/debug` and `build/clion/release`. Enable
`BUILD_TESTING` and reload CMake after changing the image. Use the SQLite
test targets under `tests/sqlite` to exercise the driver, `tests/mapping` for record mapping and `tests/schema` for DDL, foreign keys, validation and maintenance examples. The `tests/crud` targets cover SQLite CRUD, independent dispatch and the example. The `tests/query` targets cover typed and dynamic expressions, negative compilation, projections, SQLite streaming and independent eager and cursor backends.


## VS Code on Linux or WSL

Open this checkout directly in Linux or WSL with Docker running (`code .`).
If moving from the old Dev Container, open the repository in a WSL window.
Use **Developer: Reload Window** if it was already open. The C/C++ extension
(`ms-vscode.cpptools`) runs in WSL. GCC, CMake, Ninja, CTest and GDB run in
short-lived Docker containers. The Dev Containers extension is optional.

| Action | VS Code | Terminal |
|---|---|---|
| Build Debug | **Ctrl+Shift+B** | `./dev build` |
| Build and test Debug | **Tasks: Run Test Task** → **refql: test** | `./dev test` |
| Build and test Release | **Tasks: Run Task** → **refql: test release** | `./dev test release` |
| Reconfigure Debug | **Tasks: Run Task** → **refql: configure** | `./dev configure` |
| Clean Debug targets | **Tasks: Run Task** → **refql: clean** | `./dev clean` |

Use the **refql** tasks for this project. The CMake Tools extension's own build
button invokes the host compiler. Automatic host configuration is disabled in this
workspace. To debug, set a breakpoint in `tests/cpp/field_visitor.cpp`, press **F5**,
choose **refql (Docker GDB)** and select `field_visitor`.

The first build creates the Docker image if missing and copies the matching
libstdc++ headers into the ignored build directory for editor navigation.
IntelliSense may flag experimental reflection syntax that GCC accepts.
Use the build output to check compiler diagnostics.

## Docker workflow

Run `./dev image` after Dockerfile changes. Use `./dev shell` to run the underlying
commands interactively in the toolchain image.

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug -V
```

The helper mounts the source tree read-only at the same absolute path as on
the host. Each invocation can write its own build subtree. SQLite uses
`build/docker/gcc-16.2/`. The optional server workflow uses
`build/docker/postgres-gcc-16.2/`. The
`debug/` and `release/` caches persist across runs. Native presets use
`build/debug/` and `build/release/` instead. The old `build/gcc-16.2/`
directory is unused. No host compiler installation is required.

## Verified toolchain probes

The feature probes passed on Linux amd64 with GCC 16.2.0 and its bundled libstdc++,
CMake/CTest 3.31.6 and Ninja 1.12.1. The Dockerfile pins the compiler image by
digest. Debian package versions for CMake and Ninja may change on a fresh build.

| Probe | Verified behavior | Observed feature macros |
|---|---|---|
| [Field visitor](../tests/cpp/field_visitor.cpp) | Enumerate members, retain metadata with `std::define_static_array`, expand in order, read names and mutate an integer and a string via splicing | `__cpp_impl_reflection=202603`, `__cpp_expansion_statements=202506` |
| [Aggregate generation](../tests/cpp/define_aggregate.cpp) | Generate named members with `std::meta::define_aggregate`, replace an aliased string type, initialize and read the fields | `__cpp_impl_reflection=202603` |
| [Annotations](../tests/cpp/annotations.cpp) | Attach a typed member annotation with `[[=tag{42}]]` and extract its value at compile time | Covered by a compile-time assertion |
| [Standard library](../tests/cpp/expected.cpp) | `std::expected::and_then` on success and failure without reflection enabled | `__cpp_lib_expected=202211` |
| [C++23 generator](../tests/cpp/generator.cpp) | Lazy suspension, single-pass iteration and early exit | `__cpp_impl_coroutine=201902`, `__cpp_lib_generator=202207` |

M10 was tested with SQLite 3.46.1 and PostgreSQL 17.12 (libpq 17.12) in the GCC 16.2 workflow. SQLite and libpq packages follow Debian and may change on image rebuild.
