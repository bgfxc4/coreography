cmake_minimum_required(VERSION 3.8)
project(doom)

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic -O3)
endif()

# find dependencies
find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)

add_executable(sloth_core_container src/sloth_core_container.cpp)
target_include_directories(sloth_core_container PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include/${PROJECT_NAME}>)
target_compile_features(sloth_core_container PUBLIC c_std_99 cxx_std_17)  # Require C99 and C++17

install(TARGETS sloth_core_container
  DESTINATION lib/${PROJECT_NAME})

ament_package()
