cmake_minimum_required(VERSION 3.23)
project(assemble_tree)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)
find_package(Boost REQUIRED COMPONENTS filesystem program_options)

add_executable(assemble_tree)
target_sources(assemble_tree
  PRIVATE
    assemble_tree.cpp
)
target_link_libraries(assemble_tree
  PRIVATE
    Boost::headers
    Boost::filesystem
    Boost::program_options
    Threads::Threads
)
