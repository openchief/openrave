cmake_minimum_required(VERSION 3.21)
project(openrave VERSION 0.0.1 LANGUAGES CXX)

find_package(Qt6 6.8 REQUIRED COMPONENTS Quick)
qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(openrave src/main.cpp)

qt_add_qml_module(openrave
    URI OpenRave
    QML_FILES src/qml/Main.qml
)

set_target_properties(openrave PROPERTIES
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

target_link_libraries(openrave PRIVATE Qt6::Quick)
