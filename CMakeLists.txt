cmake_minimum_required(VERSION 3.28)
project(AIditor VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)
qt_standard_project_setup()

qt_add_executable(AIditor
    src/main.cpp
    src/app/MainWindow.cpp
    src/app/MainWindow.h
    src/editor/EditorWidget.cpp
    src/editor/EditorWidget.h
)

target_include_directories(AIditor PRIVATE src)
target_link_libraries(AIditor PRIVATE Qt6::Widgets)
