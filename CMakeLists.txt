cmake_minimum_required(VERSION 3.8)

project(myproject C)

set(CMAKE_C_STANDARD 11)

add_executable(main src/main.c)
target_link_libraries(main m)