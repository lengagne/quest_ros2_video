cmake_minimum_required(VERSION 3.8)
project(pepper_quest_sim)

find_package(ament_cmake REQUIRED)

install(PROGRAMS scripts/arm_teleop scripts/camera_relay scripts/head_gaze scripts/hand_teleop DESTINATION lib/${PROJECT_NAME})
install(DIRECTORY launch DESTINATION share/${PROJECT_NAME})
install(FILES README.md DESTINATION share/${PROJECT_NAME})

ament_package()
