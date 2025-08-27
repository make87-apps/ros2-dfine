# ── Build stage ────────────────────────────────────────────────────────────────
ARG ROS_DISTRO=jazzy
FROM ros:${ROS_DISTRO}-ros-base AS builder
SHELL ["/bin/bash", "-c"]
ENV DEBIAN_FRONTEND=noninteractive

# Build essentials + colcon + vision_msgs
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake python3-colcon-common-extensions \
    ros-${ROS_DISTRO}-vision-msgs \
    wget \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

# Install ONNX Runtime with architecture detection
RUN ARCH=$(dpkg --print-architecture) && \
    if [ "$ARCH" = "amd64" ]; then \
    ONNX_ARCH="x64"; \
    elif [ "$ARCH" = "arm64" ]; then \
    ONNX_ARCH="aarch64"; \
    else \
    echo "Unsupported architecture: $ARCH" && exit 1; \
    fi && \
    wget -q https://github.com/microsoft/onnxruntime/releases/download/v1.16.3/onnxruntime-linux-${ONNX_ARCH}-1.16.3.tgz \
    && tar -xzf onnxruntime-linux-${ONNX_ARCH}-1.16.3.tgz \
    && cp -r onnxruntime-linux-${ONNX_ARCH}-1.16.3/include/* /usr/local/include/ \
    && cp -r onnxruntime-linux-${ONNX_ARCH}-1.16.3/lib/* /usr/local/lib/ \
    && ldconfig \
    && rm -rf onnxruntime-linux-${ONNX_ARCH}-1.16.3*

# Workspace lives at /opt/ws; your Docker build context is the repo root (.)
WORKDIR /opt/ws
COPY . .

# Build in Release, merge-install makes a single overlay dir
RUN source /opt/ros/${ROS_DISTRO}/setup.bash && \
    colcon build \
    --merge-install \
    --cmake-args -DCMAKE_BUILD_TYPE=Release

# ── Runtime stage ──────────────────────────────────────────────────────────────
FROM ros:${ROS_DISTRO}-ros-core
SHELL ["/bin/bash", "-c"]

RUN apt-get update && apt-get install -y --no-install-recommends \
    ros-${ROS_DISTRO}-rmw-zenoh-cpp \
    ros-${ROS_DISTRO}-vision-msgs \
    jq \
    wget \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

# Install ONNX Runtime in runtime stage with architecture detection
RUN ARCH=$(dpkg --print-architecture) && \
    if [ "$ARCH" = "amd64" ]; then \
    ONNX_ARCH="x64"; \
    elif [ "$ARCH" = "arm64" ]; then \
    ONNX_ARCH="aarch64"; \
    else \
    echo "Unsupported architecture: $ARCH" && exit 1; \
    fi && \
    wget -q https://github.com/microsoft/onnxruntime/releases/download/v1.16.3/onnxruntime-linux-${ONNX_ARCH}-1.16.3.tgz \
    && tar -xzf onnxruntime-linux-${ONNX_ARCH}-1.16.3.tgz \
    && cp -r onnxruntime-linux-${ONNX_ARCH}-1.16.3/lib/* /usr/local/lib/ \
    && ldconfig \
    && rm -rf onnxruntime-linux-${ONNX_ARCH}-1.16.3*

# Copy only the built install tree
COPY --from=builder /opt/ws/install /opt/ws/install

# Copy the entrypoint script
COPY build_kit/entrypoint.sh /usr/local/bin/entrypoint.sh
RUN chmod +x /usr/local/bin/entrypoint.sh

# Optional: keep a stable domain
ENV ROS_DOMAIN_ID=87
ENV RMW_IMPLEMENTATION=rmw_zenoh_cpp

# Set production paths for the entrypoint script
ENV PROJECT_DIR=/opt/ws
ENV ROS_ENTRYPOINT=/ros_entrypoint.sh
ENV SETUP_SCRIPT=install/setup.bash
ENV PACKAGE_NAME=ros2-dfine
ENV NODE_NAME=dfine

# Use our custom entrypoint script
ENTRYPOINT ["/usr/local/bin/entrypoint.sh"]
