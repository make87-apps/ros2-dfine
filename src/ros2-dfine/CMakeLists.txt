cmake_minimum_required(VERSION 3.16)
project(ros2-dfine)

# Set policy for FetchContent timestamps
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(std_msgs REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(vision_msgs REQUIRED)

# Find ONNX Runtime
find_path(ONNXRUNTIME_INCLUDE_DIR onnxruntime_cxx_api.h PATHS /usr/local/include)
find_library(ONNXRUNTIME_LIB onnxruntime PATHS /usr/local/lib)

if(NOT ONNXRUNTIME_INCLUDE_DIR OR NOT ONNXRUNTIME_LIB)
  message(FATAL_ERROR "ONNX Runtime not found. Please install ONNX Runtime.")
endif()

# Fetch nlohmann/json
include(FetchContent)
FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

add_executable(dfine src/dfine.cpp)
ament_target_dependencies(dfine rclcpp std_msgs sensor_msgs vision_msgs)

# Include ONNX Runtime headers
target_include_directories(dfine PRIVATE ${ONNXRUNTIME_INCLUDE_DIR})

# Link libraries
target_link_libraries(dfine
  nlohmann_json::nlohmann_json
  ${ONNXRUNTIME_LIB}
)

install(TARGETS dfine
  RUNTIME DESTINATION lib/${PROJECT_NAME})

ament_package()
