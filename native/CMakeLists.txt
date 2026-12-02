cmake_minimum_required(VERSION 3.13)
project(quest_ros2_video LANGUAGES C CXX)

find_package(rclcpp REQUIRED)
find_package(sensor_msgs REQUIRED)

add_library(android-ros SHARED bridge.cpp)
target_compile_features(android-ros PRIVATE cxx_std_17)
target_link_libraries(android-ros PRIVATE log rclcpp::rclcpp ${sensor_msgs_TARGETS})
install(TARGETS android-ros DESTINATION lib)
