cmake_minimum_required(VERSION 3.16)
project(pds_dht LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(dht_node src/node/main.cpp)
add_executable(dht_controller src/controller/main.cpp)
