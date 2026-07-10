cmake_minimum_required(VERSION 3.16)
project(TransitLock VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)

# ---- Dependencies: libpqxx (C++ PostgreSQL client) ----
find_package(PkgConfig REQUIRED)
pkg_check_modules(PQXX REQUIRED libpqxx)

find_package(Threads REQUIRED)

# ---- Core library: all domain / service / infrastructure code ----
file(GLOB_RECURSE TRANSITLOCK_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/src/*.cpp")

add_library(transitlock_core STATIC ${TRANSITLOCK_SOURCES})
target_include_directories(transitlock_core PUBLIC
  "${CMAKE_SOURCE_DIR}/include"
  ${PQXX_INCLUDE_DIRS})
target_link_libraries(transitlock_core PUBLIC
  ${PQXX_LIBRARIES}
  Threads::Threads)
target_link_directories(transitlock_core PUBLIC ${PQXX_LIBRARY_DIRS})

# ---- Executables ----
function(transitlock_app name path)
  add_executable(${name} ${path})
  target_link_libraries(${name} PRIVATE transitlock_core)
endfunction()

transitlock_app(transitlock        apps/main.cpp)
transitlock_app(booking_stress      apps/booking_stress.cpp)
transitlock_app(position_simulator  apps/position_simulator.cpp)

# ---- Tests ----
enable_testing()
add_executable(unit_tests
  tests/test_main.cpp
  tests/test_routing.cpp
  tests/test_graph.cpp
  tests/test_edge_cases.cpp)
target_link_libraries(unit_tests PRIVATE transitlock_core)
add_test(NAME unit_tests COMMAND unit_tests)
