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

function(backend_library target)
    add_library(${target} STATIC ${ARGN})
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
endfunction()

backend_library(edgesense_common common/text.cpp)
backend_library(edgesense_domain domain/config.cpp domain/observation.cpp)
target_link_libraries(edgesense_domain PUBLIC edgesense_common)
target_include_directories(edgesense_domain SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

backend_library(edgesense_iio sensor/iio/acquisition_state.cpp
    sensor/iio/attribute_reader.cpp sensor/iio/device_io.cpp sensor/iio/scan.cpp sensor/iio/session.cpp)
# IIO 使用头文件中的公共领域类型，仅需链接通用文本与时间实现。
target_link_libraries(edgesense_iio PUBLIC edgesense_common)

backend_library(edgesense_models sensor/models/attributes.cpp
    sensor/models/xyz.cpp sensor/models/xyzs.cpp)
target_link_libraries(edgesense_models PUBLIC edgesense_iio)

backend_library(edgesense_feature sensor/feature/observe.cpp sensor/feature/units.cpp)
target_link_libraries(edgesense_feature PUBLIC edgesense_models edgesense_iio)
backend_library(edgesense_sound sensor/sound/capture.cpp sensor/sound/state.cpp sensor/sound/stream.cpp)
target_link_libraries(edgesense_sound PUBLIC edgesense_iio Threads::Threads PRIVATE edgesense_models)

backend_library(edgesense_sensor sensor/sensor.cpp)
target_link_libraries(edgesense_sensor PUBLIC edgesense_domain edgesense_feature edgesense_sound)
backend_library(edgesense_collector collector/collector.cpp collector/sound_operations.cpp)
target_link_libraries(edgesense_collector PUBLIC edgesense_sensor Threads::Threads)

backend_library(edgesense_backend api/serialization.cpp)
target_link_libraries(edgesense_backend PUBLIC edgesense_collector)
target_include_directories(edgesense_backend SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

# HTTP 实现只进入服务程序，核心逻辑测试不需要启动监听。
add_executable(edgesense_server main.cpp api/server.cpp)
target_include_directories(edgesense_server SYSTEM PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib"
)
target_compile_options(edgesense_server PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(edgesense_server PRIVATE edgesense_backend)

# BUILD_TESTING=OFF 可跳过测试及其 Python 依赖，适合仅部署构建。
include(CTest)
if(BUILD_TESTING)
    add_executable(edgesense_backend_tests tests/iio/unit.cpp)
    target_link_libraries(edgesense_backend_tests PRIVATE edgesense_backend)
    add_test(NAME backend_iio COMMAND edgesense_backend_tests)
    add_executable(edgesense_attribute_tests tests/iio/attributes.cpp)
    target_link_libraries(edgesense_attribute_tests PRIVATE edgesense_backend)
    add_test(NAME backend_attributes COMMAND edgesense_attribute_tests)
    set_tests_properties(backend_attributes PROPERTIES TIMEOUT 20)
    add_executable(edgesense_sound_capture_tests tests/sound/capture.cpp)
    target_link_libraries(edgesense_sound_capture_tests PRIVATE edgesense_sound)
    add_test(NAME backend_sound_capture COMMAND edgesense_sound_capture_tests)
    add_executable(edgesense_sound_operation_tests tests/sound/operations.cpp)
    target_link_libraries(edgesense_sound_operation_tests PRIVATE edgesense_collector)
    add_test(NAME backend_sound_operations COMMAND edgesense_sound_operation_tests)
    add_executable(edgesense_acquisition_tests tests/acquisition/unit.cpp)
    target_link_libraries(edgesense_acquisition_tests PRIVATE edgesense_sensor)
    add_test(NAME backend_acquisition COMMAND edgesense_acquisition_tests)
    set_tests_properties(backend_acquisition PROPERTIES TIMEOUT 20)
    set_tests_properties(backend_sound_capture backend_sound_operations PROPERTIES TIMEOUT 20)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME backend_architecture COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/acquisition/architecture.py")
    # 生成器表达式取得当前构建配置下服务程序的实际路径。
    add_test(NAME backend_http COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/api/integration.py"
        "$<TARGET_FILE:edgesense_server>"
    )
    set_tests_properties(backend_http PROPERTIES TIMEOUT 45)
    add_executable(edgesense_sound_test_server tests/api/sound_server.cpp api/server.cpp)
    target_include_directories(edgesense_sound_test_server SYSTEM PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib")
    target_link_libraries(edgesense_sound_test_server PRIVATE edgesense_backend)
    add_test(NAME backend_sound_http COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/api/sound_operations.py"
        "$<TARGET_FILE:edgesense_server>" "$<TARGET_FILE:edgesense_sound_test_server>")
    set_tests_properties(backend_sound_http PROPERTIES TIMEOUT 45)
endif()
