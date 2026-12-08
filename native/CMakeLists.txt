cmake_minimum_required(VERSION 3.13)
project(quest_ros2_video LANGUAGES C CXX)

find_package(rclcpp REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(geometry_msgs REQUIRED)
find_package(std_msgs REQUIRED)

add_library(openxr_loader SHARED IMPORTED)
set_target_properties(openxr_loader PROPERTIES
  IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/openxr-sdk/libopenxr_loader.so"
)

add_library(android-ros SHARED bridge.cpp quest_xr.cpp)
target_include_directories(android-ros PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/openxr-sdk/include")
target_compile_features(android-ros PRIVATE cxx_std_17)
target_link_libraries(android-ros PRIVATE
  EGL GLESv3 jnigraphics log openxr_loader rclcpp::rclcpp ${sensor_msgs_TARGETS} ${geometry_msgs_TARGETS} ${std_msgs_TARGETS}
)
install(TARGETS android-ros DESTINATION lib)
