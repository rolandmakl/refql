# Installing and consuming refql

## Build a local archive

Use the existing pinned Docker workflow on Linux or WSL.

| Command | Contents | Output directory |
|---|---|---|
| `./dev package` | Common headers only | `build/docker/common-gcc-16.2/package/` |
| `./dev sqlite package` | Common headers, SQLite driver and mapping | `build/docker/sqlite-gcc-16.2/package/` |
| `./dev postgres package` | Common headers, PostgreSQL driver and mapping | `build/docker/postgres-gcc-16.2/package/` |
| `./dev sqlite package-driver` | Common headers and SQLite driver | `build/docker/sqlite-gcc-16.2/driver/package/` |
| `./dev postgres package-driver` | Common headers and PostgreSQL driver | `build/docker/postgres-gcc-16.2/driver/package/` |

The commands produce Release `.tar.gz` archives using CPack. The filename
identifies the version, build platform, selected backends and linkage.
Extract one archive into a fresh prefix. For example, inside `./dev sqlite shell`
on x86-64, run

```sh
mkdir -p /tmp/refql
tar -xzf build/docker/sqlite-gcc-16.2/package/refql-0.1.0-Linux-x86_64-sqlite-static.tar.gz \
    --strip-components=1 -C /tmp/refql
```

Every archive contains public headers, installed CMake targets and the
[MIT License](../LICENSE) at `share/licenses/refql/LICENSE` by default.
Keep the copyright and permission notices when redistributing refql.
Backend archives also contain compiled refql libraries. Supply the compiler, standard library and database dependencies
separately. Use a compatible GCC and libstdc++ across the application and
libraries. The tested toolchain is GCC 16.2, CMake 3.31 and Ninja on Linux.
Version 0.1.0 is experimental. Versioned requests use exact version matching.
Rebuild consumers when upgrading. No cross-version ABI is promised.

## Consume from another project

For an application with `main.cpp`, use the following `CMakeLists.txt`.

```cmake
cmake_minimum_required(VERSION 3.31)
project(notes LANGUAGES CXX)

find_package(refql 0.1.0 EXACT CONFIG REQUIRED COMPONENTS sqlite_mapping)
add_executable(notes main.cpp)
target_link_libraries(notes PRIVATE refql::sqlite_mapping)
```

Point CMake at the extracted or installed prefix.

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/tmp/refql
cmake --build build
```

| Requested component | Target | Requirements |
|---|---|---|
| None | `refql::refql`, also `refql::reflection` | C++26 with reflection, no database discovery |
| `sqlite` | `refql::sqlite` | C++20, SQLite 3.37 or newer |
| `postgres` | `refql::postgres` | C++20, PostgreSQL 17 or newer client development files |
| `sqlite_mapping` | `refql::sqlite_mapping` | Common reflection settings, SQLite driver and schema code |
| `postgres_mapping` | `refql::postgres_mapping` | Common reflection settings, PostgreSQL driver and schema code |

Request multiple components in one call or add them in later calls.
Only requested backends trigger dependency discovery. Linking a driver
alone leaves reflection disabled. Mapping targets propagate `-freflection`
and C++26. See the [standalone test project](../tests/package/consumer/).

The [synchronous pool](CONNECTION_POOLS.md) and [async pool](ASYNC.md)
headers are included in driver and mapped packages. For a pool consumer add `find_package(Threads REQUIRED)` and
link `Threads::Threads` alongside the chosen refql target. There is no
additional refql binary for pooling.

## Standalone C++20 builds

To build and test the SQLite driver with a local C++20 toolchain and the
SQLite development files, use CMake 3.22 or newer.

```sh
cmake -S . -B build/native -G Ninja -DREFQL_BUILD_MAPPING=OFF -DREFQL_BUILD_SQLITE=ON
cmake --build build/native
ctest --test-dir build/native --output-on-failure
```

For PostgreSQL alone replace the SQLite selection with
`-DREFQL_BUILD_SQLITE=OFF -DREFQL_BUILD_POSTGRES=ON`. Use libpq 17 or newer. Set
`REFQL_TEST_POSTGRES` to a disposable database for integration tests,
or use `./dev postgres test-driver` to run with the pinned server.

`REFQL_BUILD_MAPPING=OFF` excludes schema libraries, reflected tests and
C++23/26 probes. Driver packages retain the public headers, including
the optional common reflection target. Link only the requested driver
to keep C++26 flags out of a native application. For example, use
`find_package(refql CONFIG REQUIRED COMPONENTS sqlite)` and
`target_link_libraries(notes PRIVATE refql::sqlite)`.

## Customize a build

Use CMake directly with the pinned toolchain for additional configurations.
Inside `./dev postgres shell`, the following commands install a PostgreSQL-only
shared build into a private prefix.

```sh
cmake -S . -B /tmp/refql-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=ON \
    -DREFQL_BUILD_SQLITE=OFF -DREFQL_BUILD_POSTGRES=ON
cmake --build /tmp/refql-build --parallel 3
cmake --install /tmp/refql-build --prefix /tmp/refql-postgres
```

Use `cmake --build /tmp/refql-build --target package` for an archive.
Keep GNUInstallDirs destinations relative to support relocation.

- Native CMake defaults to `REFQL_BUILD_SQLITE=ON` and `REFQL_BUILD_POSTGRES=OFF`.
  Turn both off for common headers or both on for one combined package with
  both development libraries available. The Docker helper selects both flags
  explicitly. Use a single package prefix for a combined build.
- `REFQL_INSTALL` defaults to ON for a top-level build and OFF for
  [add_subdirectory consumers](GETTING_STARTED.md#build-from-a-source-checkout).
- `REFQL_INSTALL_MAPPING=OFF` omits compiled mapping libraries and their
  imported targets from the installation while allowing reflected tests
  in the build tree. Disabling `REFQL_BUILD_MAPPING` also disables mapping
  installation.
- `BUILD_SHARED_LIBS` selects shared libraries. Static libraries are the
  default. When deploying a shared build, ensure the runtime loader can
  locate refql and the native client libraries.

Use one refql prefix per build. Named include guards prevent repeated
definitions even when a translation unit includes two copies of a header.
If the copies come from different releases, the first one included wins.
Avoid mixing a vendored checkout with installed headers.

## Verification

Run `./dev test`, `./dev sqlite test` or `./dev postgres test`. The `package.relocated` test
installs the current build under its test directory, moves it to a new path
containing a space, then configures, builds and runs a separate CMake project.
The test checks that the installed license matches the repository copy.
The consumer checks repeated includes, component discovery, C++20 drivers,
scoped pool transactions, shutdown and reflected queries through a lease. PostgreSQL execution uses the same disposable server
as the backend tests when `REFQL_TEST_POSTGRES` is set. Otherwise the
PostgreSQL consumer checks client linkage and schema generation offline.
