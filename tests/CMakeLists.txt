add_executable(test_graph test_graph.cpp)
target_link_libraries(test_graph PRIVATE copt_containers)

add_test(NAME graph_container COMMAND test_graph)

add_executable(test_frontend test_frontend.cpp)
target_link_libraries(test_frontend PRIVATE copt_frontend)
target_compile_definitions(
  test_frontend PRIVATE COPT_TEST_PROGRAMS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/programs")

add_test(NAME frontend COMMAND test_frontend)

add_executable(test_hir test_hir.cpp)
target_link_libraries(test_hir PRIVATE copt_hir)
target_compile_definitions(
  test_hir PRIVATE COPT_TEST_PROGRAMS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/programs")

add_test(NAME hir COMMAND test_hir)

add_executable(test_lir test_lir.cpp)
target_link_libraries(test_lir PRIVATE copt_lir)
target_compile_definitions(
  test_lir PRIVATE COPT_TEST_PROGRAMS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/programs")

add_test(NAME lir COMMAND test_lir)

add_executable(test_opt test_opt.cpp)
target_link_libraries(test_opt PRIVATE copt_lir)
target_compile_definitions(
  test_opt PRIVATE COPT_TEST_PROGRAMS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/programs")

add_test(NAME opt COMMAND test_opt)
