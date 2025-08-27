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
target_link_libraries(dfine nlohmann_json::nlohmann_json)

install(TARGETS dfine
  RUNTIME DESTINATION lib/${PROJECT_NAME})

ament_package()
