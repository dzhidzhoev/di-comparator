cmake_minimum_required(VERSION 3.23)

project(assemble_tree)

add_executable(assemble_tree)
target_sources(assemble_tree
  PRIVATE
    assemble_tree.cpp
)
