FROM gcc:16.2.0@sha256:ddbf0b2335b96f448abc6cbeec972da9b02a6ea9015b81445596d86bde4dcea2

RUN apt-get update \
    && apt-get install -y --no-install-recommends cmake ninja-build gdb libsqlite3-dev \
    && rm -rf /var/lib/apt/lists/*

ARG REFQL_POSTGRES=OFF
RUN if [ "$REFQL_POSTGRES" = ON ]; then \
        apt-get update && apt-get install -y --no-install-recommends libpq-dev \
        && rm -rf /var/lib/apt/lists/*; \
    fi

ARG REFQL_TOOLS=OFF
RUN if [ "$REFQL_TOOLS" = ON ]; then \
        echo 'deb-src http://deb.debian.org/debian trixie main' > /etc/apt/sources.list.d/refql.list \
        && apt-get update && apt-get install -y --no-install-recommends python3 time doxygen \
        && mkdir /tmp/google-benchmark && cd /tmp/google-benchmark \
        && apt-get source --download-only benchmark=1.9.1-1 \
        && mkdir source && tar -xf benchmark_1.9.1.orig.tar.* --strip-components=1 -C source \
        && cmake -S source -B out -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DBENCHMARK_ENABLE_WERROR=OFF -DBENCHMARK_ENABLE_TESTING=OFF -DBENCHMARK_ENABLE_GTEST_TESTS=OFF \
        && cmake --build out --parallel 3 && cmake --install out \
        && cd / && rm -rf /tmp/google-benchmark /var/lib/apt/lists/*; \
    fi

# Allow GDB to load only the libstdc++ pretty-printer shipped by the pinned GCC image.
RUN printf "add-auto-load-safe-path %s\n" /usr/local/lib64/libstdc++.so.*-gdb.py >> /etc/gdb/gdbinit

RUN useradd --create-home --shell /bin/bash dev
USER dev
WORKDIR /src
CMD ["bash"]
