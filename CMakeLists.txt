cmake_minimum_required(VERSION 3.16)
project(task5-server LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

add_executable(server
    source/server.cpp
    source/common.cpp
)
add_executable(client
    source/client.cpp
    source/common.cpp
)

target_include_directories(server PRIVATE includes)
target_include_directories(client PRIVATE includes)

target_link_libraries(server PRIVATE Threads::Threads)
target_link_libraries(client PRIVATE Threads::Threads)

if(WIN32)
    target_link_libraries(server PRIVATE ws2_32)
    target_link_libraries(client PRIVATE ws2_32)
endif()
