cmake_minimum_required(VERSION 3.10)
project(doom)

# Colcon passes no build type, which would otherwise leave this package at -O0
# with assert() and Eigen's bounds checks live. This is only a default: an
# explicit -DCMAKE_BUILD_TYPE=... on the colcon command line still wins.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Tune for the Orin's cores. Guarded so the workspace still configures on a host
# whose compiler rejects the flag, and scoped to CXX so it is never handed to
# nvcc (which needs -Xcompiler for host flags).
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(-mcpu=native HAVE_MCPU_NATIVE)
if(HAVE_MCPU_NATIVE)
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-mcpu=native>)
endif()

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# find dependencies
find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rclcpp_components REQUIRED)
find_package(class_loader REQUIRED)
find_package(diagnostic_msgs REQUIRED)
find_package(backward_ros REQUIRED)

add_executable(sloth_core_container
  src/sloth_core_container.cpp
  src/container_config.cpp
  src/cpu_affinity.cpp
  src/node_loader.cpp
  src/thread_cpu_monitor.cpp
)
ament_target_dependencies(sloth_core_container rclcpp rclcpp_components class_loader diagnostic_msgs)
target_include_directories(sloth_core_container PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include/${PROJECT_NAME}>
)
target_compile_features(sloth_core_container PUBLIC c_std_99 cxx_std_20)  # Require C99 and C++20

install(TARGETS sloth_core_container
  DESTINATION lib/${PROJECT_NAME})

ament_package()
