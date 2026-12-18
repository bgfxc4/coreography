cmake_minimum_required(VERSION 3.10)
project(coreography)

# Colcon passes no build type, which would otherwise leave this package at -O0
# with assert() and Eigen's bounds checks live. This is only a default: an
# explicit -DCMAKE_BUILD_TYPE=... on the colcon command line still wins.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Tune for the build machine's CPU. ARM compilers take -mcpu=native, x86 compilers
# take -march=native (and only warn that -mcpu is deprecated, so the check below
# can't tell them apart). Guarded so the package still configures with a compiler
# that rejects the flag, and scoped to CXX so it is never handed to nvcc.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|arm)")
  set(NATIVE_FLAG -mcpu=native)
else()
  set(NATIVE_FLAG -march=native)
endif()
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(${NATIVE_FLAG} HAVE_NATIVE_FLAG)
if(HAVE_NATIVE_FLAG)
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:${NATIVE_FLAG}>)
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

add_executable(coreography
  src/coreography.cpp
  src/container_config.cpp
  src/cpu_affinity.cpp
  src/node_loader.cpp
  src/thread_cpu_monitor.cpp
)
ament_target_dependencies(coreography rclcpp rclcpp_components class_loader diagnostic_msgs)
target_include_directories(coreography PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include/${PROJECT_NAME}>
)
target_compile_features(coreography PUBLIC c_std_99 cxx_std_20)  # Require C99 and C++20

install(TARGETS coreography
  DESTINATION lib/${PROJECT_NAME})

install(DIRECTORY config
  DESTINATION share/${PROJECT_NAME})

ament_package()
