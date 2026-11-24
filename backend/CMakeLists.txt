# 构建入口：核心静态库、HTTP 可执行程序及可选主机测试。
cmake_minimum_required(VERSION 3.16)
project(EdgeSenseBackend LANGUAGES CXX)

# 使用标准 C++17，并生成供编辑器查询的编译命令。
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 由平台提供线程链接参数，供采集线程及 HTTP 使用。
find_package(Threads REQUIRED)

option(EDGESENSE_SANITIZERS "Enable address and undefined-behavior sanitizers" OFF)
if(EDGESENSE_SANITIZERS)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

add_library(edgesense_core STATIC common/support.cpp domain/observation.cpp
    sensor/device_io.cpp sensor/iio.cpp sensor/iio_session.cpp sensor/scan.cpp sensor/catalog.cpp sensor/feature.cpp sensor/waveform.cpp sensor/waveform_parameters.cpp
    sensor/sensor.cpp collector/collector.cpp)
target_include_directories(edgesense_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(edgesense_core PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(edgesense_core PUBLIC Threads::Threads)

add_library(edgesense_api STATIC api/config.cpp api/serialization.cpp api/server.cpp)
target_link_libraries(edgesense_api PUBLIC edgesense_core)
target_compile_options(edgesense_api PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(edgesense_api SYSTEM
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib")

# 应用入口链接 HTTP 与核心采集库。
add_executable(edgesense_server main.cpp)
target_compile_options(edgesense_server PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(edgesense_server PRIVATE edgesense_api)

# BUILD_TESTING=OFF 可跳过测试及其 Python 依赖，适合仅部署构建。
include(CTest)
if(BUILD_TESTING)
    add_executable(edgesense_backend_tests tests/iio/unit.cpp)
    target_link_libraries(edgesense_backend_tests PRIVATE edgesense_api)
    add_test(NAME backend_iio COMMAND edgesense_backend_tests)
    add_executable(edgesense_attribute_tests tests/iio/attributes.cpp)
    target_link_libraries(edgesense_attribute_tests PRIVATE edgesense_api)
    add_test(NAME backend_attributes COMMAND edgesense_attribute_tests)
    set_tests_properties(backend_attributes PROPERTIES TIMEOUT 20)
    add_executable(edgesense_waveform_capture_tests tests/waveform/capture.cpp)
    target_link_libraries(edgesense_waveform_capture_tests PRIVATE edgesense_core)
    add_test(NAME backend_waveform_capture COMMAND edgesense_waveform_capture_tests)
    add_executable(edgesense_waveform_operation_tests tests/waveform/operations.cpp)
    target_link_libraries(edgesense_waveform_operation_tests PRIVATE edgesense_core)
    add_test(NAME backend_waveform_operations COMMAND edgesense_waveform_operation_tests)
    add_executable(edgesense_acquisition_tests tests/acquisition/unit.cpp)
    target_link_libraries(edgesense_acquisition_tests PRIVATE edgesense_core)
    add_test(NAME backend_acquisition COMMAND edgesense_acquisition_tests)
    set_tests_properties(backend_acquisition PROPERTIES TIMEOUT 20)
    set_tests_properties(backend_waveform_capture PROPERTIES TIMEOUT 20)
    set_tests_properties(backend_waveform_operations PROPERTIES TIMEOUT 45)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME backend_architecture COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/acquisition/architecture.py")
    # 生成器表达式取得当前构建配置下服务程序的实际路径。
    add_test(NAME backend_http COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/api/integration.py"
        "$<TARGET_FILE:edgesense_server>"
    )
    set_tests_properties(backend_http PROPERTIES TIMEOUT 45)
    add_executable(edgesense_waveform_test_server tests/api/waveform_server.cpp)
    target_link_libraries(edgesense_waveform_test_server PRIVATE edgesense_api)
    add_test(NAME backend_waveform_http COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/api/waveform_operations.py"
        "$<TARGET_FILE:edgesense_server>" "$<TARGET_FILE:edgesense_waveform_test_server>")
    set_tests_properties(backend_waveform_http PROPERTIES TIMEOUT 45)
endif()
