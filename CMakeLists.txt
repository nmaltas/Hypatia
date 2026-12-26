cmake_minimum_required(VERSION 3.16)
project(Hypatia VERSION 1.0 LANGUAGES CXX)
include(GNUInstallDirs)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

qt_standard_project_setup()

configure_file(resources/hypatia.desktop.in hypatia.desktop @ONLY)

qt_add_executable(hypatia
    src/main.cpp
    resources/hypatia.qrc
)

target_link_libraries(hypatia PRIVATE Qt6::Widgets)

install(TARGETS hypatia RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/hypatia.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES resources/hypatia.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
