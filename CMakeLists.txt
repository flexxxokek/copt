cmake_minimum_required(VERSION 3.16)

project(copt_compiler LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Header-only library with the graph and tree containers.
add_library(copt_containers INTERFACE)
target_include_directories(
  copt_containers INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(copt_containers INTERFACE cxx_std_20)

# Lab02 frontend: lexer, parser and AST.
add_library(
  copt_frontend STATIC
  src/frontend/ast.cpp
  src/frontend/ast_printer.cpp
  src/frontend/diagnostic.cpp
  src/frontend/lexer.cpp
  src/frontend/parser.cpp
  src/frontend/semantic.cpp
  src/frontend/token.cpp)
target_include_directories(copt_frontend PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(copt_frontend PUBLIC cxx_std_20)

# Lab04 HIR: linear IR, CFG, builder and validator.
add_library(
  copt_hir STATIC
  src/hir/hir.cpp
  src/hir/hir_builder.cpp
  src/hir/hir_cfg.cpp
  src/hir/hir_printer.cpp
  src/hir/hir_validator.cpp
  src/hir/optimizer.cpp)
target_include_directories(copt_hir PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(copt_hir PUBLIC copt_frontend)
target_compile_features(copt_hir PUBLIC cxx_std_20)

# Low-level IR and C code generation (pseudo-assembler header).
add_library(
  copt_lir STATIC
  src/lir/lir.cpp
  src/lir/lir_lower.cpp
  src/lir/optimizer.cpp
  src/codegen/codegen_c.cpp)
target_include_directories(copt_lir PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(copt_lir PUBLIC copt_hir)
target_compile_features(copt_lir PUBLIC cxx_std_20)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(copt_containers INTERFACE -Wall -Wextra -Wpedantic)
  target_compile_options(copt_frontend PRIVATE -Wall -Wextra -Wpedantic)
  target_compile_options(copt_hir PRIVATE -Wall -Wextra -Wpedantic)
  target_compile_options(copt_lir PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(copt_demo src/main.cpp)
target_link_libraries(copt_demo PRIVATE copt_containers)

add_executable(copt_frontend_cli src/frontend_main.cpp)
target_link_libraries(copt_frontend_cli PRIVATE copt_lir)

# Автоматическая загрузка и сборка chibicc через CMake FetchContent.
option(COPT_FETCH_CHIBICC
       "Download and build chibicc for generated C validation" ON)
if(COPT_FETCH_CHIBICC)
  include(FetchContent)
  FetchContent_Declare(
    chibicc
    GIT_REPOSITORY https://github.com/rui314/chibicc.git
    GIT_TAG 90d1f7f199cc55b13c7fdb5839d1409806633fdb)
  FetchContent_MakeAvailable(chibicc)

  find_program(COPT_MAKE_EXECUTABLE NAMES make gmake REQUIRED)
  set(COPT_CHIBICC_BUILD_DIR "${CMAKE_BINARY_DIR}/chibicc")
  set(COPT_CHIBICC_EXECUTABLE "${COPT_CHIBICC_BUILD_DIR}/chibicc")
  file(GLOB COPT_CHIBICC_SOURCES "${chibicc_SOURCE_DIR}/*.c")
  add_custom_command(
    OUTPUT "${COPT_CHIBICC_EXECUTABLE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${COPT_CHIBICC_BUILD_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${chibicc_SOURCE_DIR}" "${COPT_CHIBICC_BUILD_DIR}"
    COMMAND "${COPT_MAKE_EXECUTABLE}" -C "${COPT_CHIBICC_BUILD_DIR}" chibicc
    DEPENDS "${chibicc_SOURCE_DIR}/Makefile"
            "${chibicc_SOURCE_DIR}/chibicc.h"
            ${COPT_CHIBICC_SOURCES}
    COMMENT "Building fetched chibicc"
    VERBATIM)
  add_custom_target(chibicc ALL DEPENDS "${COPT_CHIBICC_EXECUTABLE}")
  message(STATUS "chibicc will be built at ${COPT_CHIBICC_EXECUTABLE}")
endif()

enable_testing()
add_subdirectory(tests)
