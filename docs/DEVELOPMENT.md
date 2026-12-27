# Development environment

Choose the scope before the command. Each scope has a dedicated GCC 16.2
image, build tree and package directory.

| Scope | Test command | Docker image | Build tree under `build/docker/` |
|---|---|---|---|
| Common | `./dev test` | `refql-common-dev:16.2` | `common-gcc-16.2/` |
| SQLite | `./dev sqlite test` | `refql-sqlite-dev:16.2` | `sqlite-gcc-16.2/` |
| PostgreSQL | `./dev postgres test` | `refql-postgres-dev:16.2` | `postgres-gcc-16.2/` |

The common suite covers the language probes, reflection, predicates, SQL
builder, independent dispatch tests and installed headers. Each backend
adds its own driver, mapping and tests. The pinned GCC base contains both
database SDKs. Derived images remove development packages outside the
selected scope. The PostgreSQL workflow starts a
disposable server for integration tests, examples and runtime benchmarks.
See [PostgreSQL setup](POSTGRES.md#build-and-test).

Native CMake keeps its SQLite default. With both development libraries
available, set `REFQL_BUILD_SQLITE=ON` and `REFQL_BUILD_POSTGRES=ON` for
a combined build including the dual-backend tests.

For standalone C++20 builds, use `./dev sqlite build-driver` or
`./dev postgres build-driver`. Replace `build-driver` with `test-driver`
to run native and package tests. These commands use a separate `driver/`
directory under the corresponding build tree and accept `debug` or `release`.
In CMake or CLion set `REFQL_BUILD_MAPPING=OFF` for the same scope.
See the [installation and archive options](PACKAGING.md).

## Optional development tools

- [Executable examples](../examples/README.md) use `REFQL_BUILD_EXAMPLES=ON`.
- [Runtime and compile measurements](BENCHMARKS.md) use `REFQL_BUILD_BENCHMARKS=ON`.
- [Generated API documentation](API.md) uses `REFQL_BUILD_DOCS=ON`.

All three options default to OFF. Examples and benchmarks require a
backend. Driver-only builds support the raw SQL example. The benchmark
suite includes reflected workloads and requires mapping. Run `./dev sqlite examples release` or `./dev postgres benchmark`,
for example. Refresh the tools image for a scope with `./dev tools-image`,
`./dev sqlite tools-image` or `./dev postgres tools-image`.

## CLion

Use the image from the table above with Ninja and separate build directories
per profile. Set both `REFQL_BUILD_SQLITE` and `REFQL_BUILD_POSTGRES` to
match the desired selection. For example, use `refql-sqlite-dev:16.2` with
`-DREFQL_BUILD_SQLITE=ON -DREFQL_BUILD_POSTGRES=OFF` for SQLite. Enable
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

After Dockerfile changes, rebuild the desired image with `./dev image`,
`./dev sqlite image` or `./dev postgres image`. Choose the same prefix for
`shell`. The interactive shell seeds new CMake trees with that selection.

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug -V
```

The helper mounts the source tree read-only at the same absolute path as on
the host. Each invocation can write its own build subtree. The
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

The [mixed-standard tests](../tests/cpp/mixed.cpp) link a C++20 callback
implementation to C++23 and reflected C++26 clients. Installed driver
consumers also check that reflection flags stay off in C++20. In addition
to the pinned compiler, the SQLite driver-only suite passed with GCC 11
and Clang 14 using libstdc++ 11, SQLite 3.37.2 and CMake 3.22 on Linux.
Both native umbrella headers compiled with those compilers. PostgreSQL
integration tests ran with the pinned GCC toolchain.

M10 was tested with SQLite 3.46.1 and PostgreSQL 17.12 (libpq 17.12) in the GCC 16.2 workflow. The database development packages come from the pinned base image.
