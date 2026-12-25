cmake_minimum_required(VERSION 3.24)
project(inference_engine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ENGINE_WITH_CUDA "Enable CUDA and NVML GPU discovery" ON)
option(ENGINE_BUILD_TESTS "Build unit tests" ON)

set(ENGINE_HAS_CUDA OFF)
if(ENGINE_WITH_CUDA)
    find_package(CUDAToolkit QUIET)
    if(CUDAToolkit_FOUND)
        set(ENGINE_HAS_CUDA ON)
        message(STATUS "CUDA Toolkit found: ${CUDAToolkit_VERSION}")
    else()
        message(WARNING "ENGINE_WITH_CUDA=ON, but CUDAToolkit was not found. Building without CUDA support.")
    endif()
endif()

include(FetchContent)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    CLI11
    GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
    GIT_TAG v2.4.2
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.3
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG v0.18.3
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(nlohmann_json CLI11 spdlog httplib)

set(ENGINE_CORE_SOURCES
    src/hardware/GPUDiscovery.cpp
    src/hardware/CPUDiscovery.cpp
    src/hardware/HardwareProfiler.cpp
    src/model/ModelInspector.cpp
    src/memory/MemoryManager.cpp
    src/scheduler/PlacementPlanner.cpp
    src/optimizer/AutoTuner.cpp
    src/runner/BenchRunner.cpp
    src/monitor/SystemMonitor.cpp
    src/api/ToolExecutor.cpp
    src/api/MonitorServer.cpp
)

add_library(engine_core STATIC ${ENGINE_CORE_SOURCES})
target_include_directories(engine_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_core PUBLIC
    nlohmann_json::nlohmann_json
    spdlog::spdlog
    httplib::httplib
)

if(ENGINE_HAS_CUDA)
    target_compile_definitions(engine_core PUBLIC ENGINE_HAS_CUDA=1)
    target_link_libraries(engine_core PUBLIC CUDA::cudart CUDA::nvml)
else()
    target_compile_definitions(engine_core PUBLIC ENGINE_HAS_CUDA=0)
endif()

if(MSVC)
    target_compile_options(engine_core PRIVATE /W4)
else()
    target_compile_options(engine_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(engine src/main.cpp)
target_link_libraries(engine PRIVATE engine_core CLI11::CLI11)

if(ENGINE_BUILD_TESTS)
    enable_testing()
    add_executable(test_gguf_parser tests/test_gguf_parser.cpp)
    target_link_libraries(test_gguf_parser PRIVATE engine_core)
    add_test(NAME gguf_parser_test COMMAND test_gguf_parser)

    add_executable(test_planner tests/test_planner.cpp)
    target_link_libraries(test_planner PRIVATE engine_core)
    add_test(NAME planner_test COMMAND test_planner)

    add_executable(test_monitor tests/test_monitor.cpp)
    target_link_libraries(test_monitor PRIVATE engine_core)
    add_test(NAME monitor_test COMMAND test_monitor)

    add_executable(test_tools tests/test_tools.cpp)
    target_link_libraries(test_tools PRIVATE engine_core)
    add_test(NAME tools_test COMMAND test_tools)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME bench_e2e_test COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_bench_e2e.py)
    endif()
endif()
