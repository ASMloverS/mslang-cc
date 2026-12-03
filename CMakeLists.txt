cmake_minimum_required(VERSION 3.20)
project(mslang VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(MSLANG_BUILD_TESTS "Build tests" ON)
option(MSLANG_BUILD_SHARED "Build shared library" OFF)
option(MSLANG_ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(MSLANG_STRICT_WARNINGS "Treat warnings as errors" ON)

if(MSLANG_BUILD_SHARED)
  set(MSLANG_LIBRARY_TYPE SHARED)
else()
  set(MSLANG_LIBRARY_TYPE STATIC)
endif()

configure_file(
    "${PROJECT_SOURCE_DIR}/include/mslang/version.h.in"
    "${PROJECT_BINARY_DIR}/include/mslang/version.h"
    @ONLY)

function(mslang_apply_warnings target)
  if(MSLANG_STRICT_WARNINGS)
    if(MSVC)
      target_compile_options(${target} PRIVATE /W4 /WX)
    else()
      target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
  endif()
endfunction()

function(mslang_apply_asan target)
  if(MSLANG_ENABLE_ASAN AND NOT MSVC)
    target_compile_options(${target} PRIVATE -fsanitize=address)
    target_link_options(${target} PRIVATE -fsanitize=address)
  endif()
endfunction()

set(MSLANG_SOURCES
    src/api/ms_call.c
    src/api/ms_container.c
    src/api/ms_error.c
    src/api/ms_gc.c
    src/api/ms_object.c
    src/api/ms_module.c
    src/api/ms_state.c
    src/compiler/ms_compiler.c
    src/compiler/ms_fstring.c
    src/compiler/ms_scope.c
    src/object/ms_class.c
    src/object/ms_ctype.c
    src/object/ms_dict.c
    src/object/ms_exception.c
    src/object/ms_format.c
    src/object/ms_iterator.c
    src/object/ms_list.c
    src/object/ms_bigint.c
    src/object/ms_slice.c
    src/object/ms_module.c
    src/object/ms_object.c
    src/object/ms_operator.c
    src/object/ms_str_op.c
    src/object/ms_string.c
    src/core/ms_common.c
    src/core/ms_memory.c
    src/core/ms_diag.c
    src/gc/ms_gc.c
    src/lexer/ms_lexer.c
    src/module/ms_module.c
    src/parser/ms_ast.c
    src/parser/ms_parser.c
    src/platform/ms_path.c
    src/vm/ms_builtin.c
    src/vm/ms_eval.c
    src/vm/ms_function.c
    src/vm/ms_opcode.c
    src/vm/ms_proto.c
    src/vm/ms_state.c
    src/vm/ms_upvalue.c
    src/vm/ms_vm.c
    stdlib/ms_stdlib.c
    stdlib/ms_std_math.c
    stdlib/fmt/ms_mod_fmt.c
    stdlib/strings/ms_mod_strings.c)
add_library(mslang ${MSLANG_LIBRARY_TYPE} ${MSLANG_SOURCES})
if(MSLANG_BUILD_SHARED)
  target_compile_definitions(mslang
      PRIVATE MSLANG_BUILD_SHARED
      PUBLIC MSLANG_SHARED)
endif()
target_include_directories(mslang
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
        "${PROJECT_BINARY_DIR}/include"
    PRIVATE
        "${PROJECT_SOURCE_DIR}/src"
        "${PROJECT_SOURCE_DIR}")
mslang_apply_warnings(mslang)
mslang_apply_asan(mslang)
if(NOT WIN32)
  target_link_libraries(mslang PRIVATE m)
endif()

if(MSLANG_BUILD_SHARED AND MSLANG_BUILD_TESTS)
  add_library(mslang_test_internal STATIC ${MSLANG_SOURCES})
  target_include_directories(mslang_test_internal
      PUBLIC
          "${PROJECT_SOURCE_DIR}/include"
          "${PROJECT_BINARY_DIR}/include"
      PRIVATE
          "${PROJECT_SOURCE_DIR}/src"
          "${PROJECT_SOURCE_DIR}")
  mslang_apply_warnings(mslang_test_internal)
  mslang_apply_asan(mslang_test_internal)
  if(NOT WIN32)
    target_link_libraries(mslang_test_internal PRIVATE m)
  endif()
endif()

add_executable(mslang-cli
    src/cli/main.c
    src/cli/ms_cli_error.c
    src/cli/ms_repl.c
    src/platform/ms_terminal.c)
target_link_libraries(mslang-cli PRIVATE mslang)
target_include_directories(mslang-cli PRIVATE "${PROJECT_SOURCE_DIR}/src")
set_target_properties(mslang-cli PROPERTIES OUTPUT_NAME mslang)
mslang_apply_warnings(mslang-cli)
mslang_apply_asan(mslang-cli)

add_executable(embed-example examples/embed_demo.c)
target_link_libraries(embed-example PRIVATE mslang)
mslang_apply_warnings(embed-example)
mslang_apply_asan(embed-example)

if(MSLANG_BUILD_TESTS)
  enable_testing()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME embed-demo
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/run_embed_test.py"
          --executable "$<TARGET_FILE:embed-example>"
          --expected "${PROJECT_SOURCE_DIR}/tests/fixtures/embed_demo.out")
  add_test(NAME embed-demo-file
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/run_embed_test.py"
          --executable "$<TARGET_FILE:embed-example>"
          --expected "${PROJECT_SOURCE_DIR}/tests/fixtures/embed_demo.out"
          --script "${PROJECT_SOURCE_DIR}/tests/fixtures/embed_fib.ms")
  add_test(NAME test_no_root_artifacts
      COMMAND "${Python3_EXECUTABLE}"
          "${PROJECT_SOURCE_DIR}/tools/check_build_artifacts.py"
          "${PROJECT_SOURCE_DIR}")
  function(mslang_add_c_test name)
    add_executable(${name} "tests/c/${name}.c")
    target_include_directories(${name} PRIVATE "${PROJECT_SOURCE_DIR}/tests/c")
    target_include_directories(${name} PRIVATE "${PROJECT_SOURCE_DIR}/src")
    if(MSLANG_BUILD_SHARED AND NOT "${name}" STREQUAL "test_c_api")
      target_link_libraries(${name} PRIVATE mslang_test_internal)
    else()
      target_link_libraries(${name} PRIVATE mslang)
    endif()
    mslang_apply_warnings(${name})
    mslang_apply_asan(${name})
    if(MSVC)
      # do { ... } while (0) in ms_test.h triggers C4127 (constant conditional).
      target_compile_options(${name} PRIVATE /wd4127)
    endif()
    add_test(NAME ${name} COMMAND ${name})
  endfunction()
  mslang_add_c_test(test_ms_test)
  mslang_add_c_test(test_c_api)
  mslang_add_c_test(test_gc)
  mslang_add_c_test(test_object)
  mslang_add_c_test(test_format)
  mslang_add_c_test(test_string)
  mslang_add_c_test(test_common)
  mslang_add_c_test(test_memory)
  mslang_add_c_test(test_module)
  mslang_add_c_test(test_path)
  mslang_add_c_test(test_diag)
  mslang_add_c_test(test_lexer)
  mslang_add_c_test(test_parser)
  mslang_add_c_test(test_opcode)
  mslang_add_c_test(test_proto)
  mslang_add_c_test(test_compiler)
  mslang_add_c_test(test_vm)
  add_test(NAME test_ms_scripts
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/run_tests.py"
          --mslang "$<TARGET_FILE:mslang-cli>")
endif()
