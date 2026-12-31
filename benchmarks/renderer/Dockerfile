ARG TOOLS_IMAGE
FROM ${TOOLS_IMAGE}
USER root
RUN apt-get -o Acquire::Retries=3 update \
    && apt-get -o Acquire::Retries=3 install -y --no-install-recommends valgrind=1:3.24.0-3 \
    && rm -rf /var/lib/apt/lists/*
USER dev
