cmake_minimum_required(VERSION 3.24)
project(GrowtopiaLab VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "GrowtopiaLab requires Windows x64.")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8 /EHsc)
endif()

add_library(lab_scanner STATIC src/scanner.cpp)
target_include_directories(lab_scanner PUBLIC include)
target_link_libraries(lab_scanner PUBLIC bcrypt)

add_executable(lab-scan src/scan_cli.cpp)
target_link_libraries(lab-scan PRIVATE lab_scanner)

add_library(lab_runtime STATIC src/runtime.cpp)
target_include_directories(lab_runtime PUBLIC include)
target_link_libraries(lab_runtime PUBLIC advapi32)

add_library(GrowtopiaName SHARED src/dll.cpp)
target_include_directories(GrowtopiaName PRIVATE include)
target_link_libraries(GrowtopiaName PRIVATE advapi32)

add_executable(GrowtopiaLabFixture src/fixture.cpp)
target_link_libraries(GrowtopiaLabFixture PRIVATE lab_runtime)

set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
if(NOT EXISTS "${IMGUI_DIR}/imgui.cpp")
  message(FATAL_ERROR "Dear ImGui is missing. Run setup-deps.ps1 first.")
endif()
add_executable(GrowtopiaLab WIN32 src/gui.cpp
  ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
  ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp)
target_include_directories(GrowtopiaLab PRIVATE ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_link_libraries(GrowtopiaLab PRIVATE lab_scanner lab_runtime d3d11 dxgi d3dcompiler comdlg32)

include(CTest)
if(BUILD_TESTING)
  add_executable(scanner_tests tests/scanner_tests.cpp)
  target_link_libraries(scanner_tests PRIVATE lab_scanner)
  add_test(NAME scanner_core COMMAND scanner_tests)
  add_test(NAME dll_roundtrip COMMAND GrowtopiaLabFixture --self-test $<TARGET_FILE:GrowtopiaName>)
  set_tests_properties(dll_roundtrip PROPERTIES TIMEOUT 30)
endif()
