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

# 设备与采集逻辑独立于 HTTP，便于在主机夹具中验证。
add_library(edgesense_backend STATIC
    sensor/iio/text.cpp
    sensor/iio/session.cpp
    sensor/feature/observe.cpp
    sensor/sound/state.cpp
    sensor/sensor.cpp
    sensor/sensor.hpp
    sensor/feature/channels.cpp
    sensor/models/attributes.cpp
    sensor/iio/attribute_reader.cpp
    sensor/iio/acquisition_state.cpp
    sensor/iio/scan.cpp
    sensor/sound/capture.cpp
    sensor/iio/device_io.cpp
    sensor/sound/stream.cpp
    sensor/models/xyz.cpp
    sensor/models/xyzs.cpp
    sensor/feature/units.cpp
    domain/config.cpp
    collector/collector.cpp
    collector/sound_operations.cpp
    collector/collector.hpp
    api/serialization.cpp
)

# PUBLIC 表示这些头文件路径与线程依赖也传递给链接此库的目标。
target_include_directories(edgesense_backend PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/sensor"
    "${CMAKE_CURRENT_SOURCE_DIR}/collector"
)
target_link_libraries(edgesense_backend PUBLIC Threads::Threads)
# 第三方头文件随源码提供；SYSTEM 将其作为外部头文件处理。
target_include_directories(edgesense_backend SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
)
target_compile_options(edgesense_backend PRIVATE -Wall -Wextra -Wpedantic)

# 可选内存/未定义行为检查；编译和链接参数必须同时启用。
option(EDGESENSE_SANITIZERS "Enable address and undefined-behavior sanitizers" OFF)
if(EDGESENSE_SANITIZERS)
    target_compile_options(edgesense_backend PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(edgesense_backend PUBLIC -fsanitize=address,undefined)
endif()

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
    target_link_libraries(edgesense_sound_capture_tests PRIVATE edgesense_backend)
    add_test(NAME backend_sound_capture COMMAND edgesense_sound_capture_tests)
    add_executable(edgesense_sound_operation_tests tests/sound/operations.cpp)
    target_link_libraries(edgesense_sound_operation_tests PRIVATE edgesense_backend)
    add_test(NAME backend_sound_operations COMMAND edgesense_sound_operation_tests)
    add_executable(edgesense_acquisition_tests tests/acquisition/unit.cpp)
    target_link_libraries(edgesense_acquisition_tests PRIVATE edgesense_backend)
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
