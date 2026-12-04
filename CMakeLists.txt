cmake_minimum_required(VERSION 4.0)
project(Karger)

set(CMAKE_CXX_STANDARD 23)

add_executable(Karger ECLgraph.h ECL-CC_11.cpp)
add_executable(Basic basic.cpp ECLgraph.h)
add_executable(Karger-orig ECL-original.cpp ECLgraph.h)
add_executable(ECLKarger ECLgraph.h ECLKarger.cpp)
#add_executable(ECLKargerDev ECLgraph.h)
add_executable(ECLKargerSlim ECLgraph.h ECLKargerSlim.cpp)
target_include_directories(ECLKarger PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/indicators/include)
#target_include_directories(ECLKargerDev PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/indicators/include)

add_subdirectory(igraph)

add_executable(EGRigraph EGRigraph.h karger_helper.h karger_helper.cpp EGRigraph.cpp)
target_link_libraries(EGRigraph PRIVATE igraph)

