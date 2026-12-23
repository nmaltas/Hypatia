cmake_minimum_required(VERSION 3.16)
project(Hypatia VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

qt_standard_project_setup()

qt_add_executable(hypatia
    src/main.cpp
)

target_link_libraries(hypatia PRIVATE Qt6::Widgets)
