cmake_minimum_required(VERSION 3.22)

project(hiasm
    VERSION 6.0.0.0
    DESCRIPTION "HiAsm IDE"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

option(HIASM_BUILD_RTCG_ONLY "Build RTCG without the IDE or GUI dependencies" OFF)
if(HIASM_BUILD_RTCG_ONLY)
    add_subdirectory(src/RTCG)
    return()
endif()

include(CTest)
include(cmake/CodegenBridge.cmake)
add_subdirectory(src/qt)
add_subdirectory(src/RTCG)
add_dependencies(hiasm rtcg_codegen)
include(cmake/QtPackages.cmake)

option(HIASM_BUILD_FTCG "Build the optional Free Pascal generator" OFF)
if(HIASM_BUILD_FTCG)
    add_subdirectory(src/FTCG)
endif()

if(BUILD_TESTING)
    add_test(NAME qt_mcp COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_mcp_test.py" "$<TARGET_FILE:hiasm>")
    set_tests_properties(qt_mcp PROPERTIES TIMEOUT 250)
    add_test(NAME qt_native_projects COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_native_projects_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_core_lessons COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_core_lessons_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    set_tests_properties(qt_core_lessons PROPERTIES TIMEOUT 360)
    add_test(NAME qt_fasm_package COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_fasm_package_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}"
        "$<TARGET_FILE:Qt6::lrelease>")
    set_tests_properties(qt_fasm_package PROPERTIES TIMEOUT 170)
    add_test(NAME qt_widget_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_widget_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_control_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_control_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_graphics_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_graphics_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_window_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_window_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    find_package(Qt6 6.9 REQUIRED COMPONENTS LinguistTools OPTIONAL_COMPONENTS MultimediaWidgets SerialPort)
    add_test(NAME qt_crossplatform_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_crossplatform_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}"
        "$<TARGET_EXISTS:Qt6::SerialPort>")
    set_tests_properties(qt_crossplatform_ports PROPERTIES TIMEOUT 480)
    add_test(NAME qt_package_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_package_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}"
        "$<TARGET_EXISTS:Qt6::MultimediaWidgets>" "$<TARGET_EXISTS:Qt6::SerialPort>")
    add_test(NAME qt_internet_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_internet_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_database_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_database_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_string_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_string_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_file_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_file_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_logical_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_logical_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_array_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_array_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_tools_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_tools_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_helpers_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_helpers_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME qt_linguist_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_linguist_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}"
        "$<TARGET_FILE:Qt6::lrelease>")
    set_tests_properties(qt_linguist_ports PROPERTIES TIMEOUT 380)
    add_test(NAME qt_system_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_system_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}"
        "$<TARGET_EXISTS:Qt6::MultimediaWidgets>")
    add_test(NAME qt_media_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_media_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}"
        "$<TARGET_EXISTS:Qt6::MultimediaWidgets>")
    add_library(qt_special_library SHARED tests/qt_special_library.cpp)
    target_include_directories(qt_special_library PRIVATE packs/cpp/qt)
    add_test(NAME qt_special_ports COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/qt_special_ports_test.py" "$<TARGET_FILE:hiasm>" "${PROJECT_SOURCE_DIR}"
        "$<TARGET_FILE:qt_special_library>" "$<TARGET_EXISTS:Qt6::SerialPort>")
    if(WIN32)
        get_filename_component(widget_test_qt "${Qt6_DIR}/../../.." ABSOLUTE)
        set_tests_properties(qt_widget_ports qt_control_ports qt_graphics_ports qt_window_ports qt_package_ports qt_system_ports qt_media_ports qt_internet_ports qt_database_ports qt_string_ports qt_file_ports qt_logical_ports qt_array_ports qt_tools_ports qt_helpers_ports qt_linguist_ports qt_special_ports qt_crossplatform_ports PROPERTIES ENVIRONMENT "QT_PLUGIN_PATH=${widget_test_qt}/plugins"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${widget_test_qt}/bin")
    endif()
    add_executable(runner_payload_test tests/runner_payload_test.cpp)
    target_include_directories(runner_payload_test PRIVATE src)
    add_test(NAME runner_payload COMMAND runner_payload_test)
    if(EXISTS "${PROJECT_SOURCE_DIR}/packs/cpp/code/core_runtime.h")
        add_executable(cpp_core_runtime_test tests/cpp_core_runtime_test.cpp)
        add_test(NAME cpp_core_runtime COMMAND cpp_core_runtime_test)
    endif()
endif()
