FROM gcc:16.2.0@sha256:ddbf0b2335b96f448abc6cbeec972da9b02a6ea9015b81445596d86bde4dcea2

RUN apt-get update \
    && apt-get install -y --no-install-recommends cmake ninja-build gdb \
    && rm -rf /var/lib/apt/lists/*

# Share the expensive tooling layer across backend-specific images.
ARG REFQL_TOOLS=OFF
RUN if [ "$REFQL_TOOLS" = ON ]; then \
        echo 'deb-src http://deb.debian.org/debian trixie main' > /etc/apt/sources.list.d/refql.list \
        && apt-get -o Acquire::Retries=3 update && apt-get -o Acquire::Retries=3 install -y --no-install-recommends python3 time doxygen \
        && mkdir /tmp/google-benchmark && cd /tmp/google-benchmark \
        && apt-get source --download-only benchmark=1.9.1-1 \
        && mkdir source && tar -xf benchmark_1.9.1.orig.tar.* --strip-components=1 -C source \
        && cmake -S source -B out -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DBENCHMARK_ENABLE_WERROR=OFF -DBENCHMARK_ENABLE_TESTING=OFF -DBENCHMARK_ENABLE_GTEST_TESTS=OFF \
        && cmake --build out --parallel 3 && cmake --install out \
        && cd / && rm -rf /tmp/google-benchmark /var/lib/apt/lists/*; \
    fi

# The pinned GCC image already ships both development packages. Exclude
# unused SDKs so a stray include or dependency fails during the build.
ARG REFQL_SQLITE=OFF
ARG REFQL_POSTGRES=OFF
RUN set --; \
    if [ "$REFQL_SQLITE" = OFF ]; then set -- "$@" libsqlite3-dev; fi; \
    if [ "$REFQL_POSTGRES" = OFF ]; then set -- "$@" libpq-dev; fi; \
    if [ "$#" -gt 0 ]; then apt-get remove -y "$@"; fi
ENV REFQL_BUILD_SQLITE=${REFQL_SQLITE} REFQL_BUILD_POSTGRES=${REFQL_POSTGRES}

# Allow GDB to load only the libstdc++ pretty-printer shipped by the pinned GCC image.
RUN printf "add-auto-load-safe-path %s\n" /usr/local/lib64/libstdc++.so.*-gdb.py >> /etc/gdb/gdbinit

RUN useradd --create-home --shell /bin/bash dev
USER dev
WORKDIR /src
CMD ["bash"]
