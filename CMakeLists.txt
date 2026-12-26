cmake_minimum_required(VERSION 3.21)
project(SoraLive LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

file(GLOB SRC ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
file(GLOB HDR ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h)

add_executable(SoraLive WIN32 ${SRC} ${HDR})
target_include_directories(SoraLive PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(SoraLive PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(SoraLive PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network winmm psapi)

set_target_properties(SoraLive PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/bin
    OUTPUT_NAME "SoraLive")
