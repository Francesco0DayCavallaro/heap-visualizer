# Dockerfile for heap-visualizer development and testing
# Usage:
#   docker build -t heapviz .
#   docker run --rm -it --cap-add=SYS_PTRACE --security-opt seccomp=unconfined \
#     -v $(pwd):/workspace heapviz

FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
ENV CC=clang
ENV CXX=clang++

# Install build dependencies and debugging tools
RUN apt-get update && apt-get install -y --no-install-recommends \
    clang \
    make \
    libdw-dev \
    libelf-dev \
    libbfd-dev \
    libiberty-dev \
    python3 \
    python3-pip \
    pkg-config \
    gdb \
    valgrind \
    strace \
    ltrace \
    procps \
    iproute2 \
    net-tools \
    vim \
    git \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

# Create workspace
WORKDIR /workspace

# Copy source
COPY . .

# Build
RUN make clean && make debug

# Default command
CMD ["/bin/bash"]