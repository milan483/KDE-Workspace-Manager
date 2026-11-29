cmake_minimum_required(VERSION 3.24)
project(KWinUnit6Fixture LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets DBus)

add_executable(kwm-unit6-fixture-window window_fixture.cpp)
target_link_libraries(kwm-unit6-fixture-window PRIVATE Qt6::Widgets Qt6::DBus)
