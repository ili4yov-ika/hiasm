find_package(Qt6 6.9 REQUIRED COMPONENTS Widgets Network Sql LinguistTools CorePrivate)

qt_wrap_ui(HIASM_PROJECT_MANAGER_UI "${PROJECT_SOURCE_DIR}/ui/ProjectManager.ui")
add_library(hiasm-project-dialog STATIC package_paths.cpp package_manifest.cpp package_installer.cpp project_manager_dialog.cpp ${HIASM_PROJECT_MANAGER_UI})
target_include_directories(hiasm-project-dialog PUBLIC "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(hiasm-project-dialog PUBLIC Qt6::Widgets PRIVATE Qt6::CorePrivate)
target_compile_definitions(hiasm-project-dialog PRIVATE HIASM_SOURCE_PACKS="${PROJECT_SOURCE_DIR}/packs")

qt_wrap_ui(HIASM_MAIN_WINDOW_UI
    "${PROJECT_SOURCE_DIR}/ui/MainWindow.ui"
    "${PROJECT_SOURCE_DIR}/ui/AboutDialog.ui"
    "${PROJECT_SOURCE_DIR}/ui/SchemeEditor.ui")
add_library(hiasm-qt-window OBJECT appearance.h array_editor.cpp array_editor.h property_image_editor.cpp property_image_editor.h
    form_canvas.cpp form_canvas.h element_config.cpp main_window.cpp main_window.h scheme_editor.cpp scheme_editor.h scheme_edit.cpp source_editor.h
    legacy_build.cpp legacy_snapshot.cpp legacy_debug.cpp legacy_debug.h external_form_editor.cpp studio_tools.cpp studio_tools.h element_editor.cpp
    scheme_diagram.cpp scheme_diagram.h workspace_panels.cpp workspace_panels.h quick_panels.cpp core_editor_script.cpp core_editor_script.h
    core_ftp_dialog.cpp core_ftp_dialog.h mcp_server.cpp mcp_server.h package_authoring.cpp package_authoring.h
    chatbot_panel.cpp chatbot_panel.h ${HIASM_MAIN_WINDOW_UI}
    "${PROJECT_SOURCE_DIR}/resources/qt_ide.qrc")
set_target_properties(hiasm-qt-window PROPERTIES
    AUTOUIC OFF
    AUTOMOC ON
    AUTORCC ON)
target_link_libraries(hiasm-qt-window PUBLIC hiasm-project-dialog Qt6::Network Qt6::Sql)
target_include_directories(hiasm-qt-window PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(hiasm-qt-window PRIVATE HIASM_SOURCE_PACKS="${PROJECT_SOURCE_DIR}/packs")
target_compile_definitions(hiasm-qt-window PRIVATE HIASM_QT_VERSION="${PROJECT_VERSION}")

qt_add_executable(hiasm WIN32 main_window_main.cpp scheme_build.cpp scheme_codegen.cpp fasm_build.cpp)
add_dependencies(hiasm rtcg_codegen)
if(WIN32)
    target_sources(hiasm-qt-window PRIVATE example_build_windows.cpp)
    target_link_libraries(hiasm-qt-window PUBLIC ole32 shell32 uuid)
    find_package(Qt6 6.9 REQUIRED COMPONENTS Xml SerialPort)
    add_library(hiasm-fasm2-runtime SHARED fasm2_runtime.cpp)
    set_target_properties(hiasm-fasm2-runtime PROPERTIES PREFIX "")
    target_link_libraries(hiasm-fasm2-runtime PRIVATE Qt6::Xml Qt6::SerialPort comdlg32)
    add_dependencies(hiasm hiasm-fasm2-runtime)
    add_custom_command(TARGET hiasm-fasm2-runtime POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:Qt6::Xml>" "$<TARGET_FILE:Qt6::SerialPort>"
            "$<TARGET_FILE_DIR:hiasm-fasm2-runtime>" VERBATIM)
    install(TARGETS hiasm-fasm2-runtime RUNTIME DESTINATION .)
    install(FILES "$<TARGET_FILE:Qt6::Xml>" "$<TARGET_FILE:Qt6::SerialPort>" DESTINATION .)
    enable_language(RC)
    set(hiasm_rc "${PROJECT_SOURCE_DIR}/resources/hiasm.rc")
    set_source_files_properties("${hiasm_rc}" PROPERTIES
        INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/resources"
        OBJECT_DEPENDS "${PROJECT_SOURCE_DIR}/resources/icons/hiasm.ico")
    target_sources(hiasm PRIVATE "${hiasm_rc}")
endif()
set_target_properties(hiasm PROPERTIES MACOSX_BUNDLE FALSE)
target_link_libraries(hiasm PRIVATE hiasm-qt-window)
if(TARGET hiasm4_cgbridge)
    add_dependencies(hiasm hiasm4_cgbridge)
    target_compile_definitions(hiasm-qt-window PRIVATE HIASM_BUILD_BRIDGE="${CGBRIDGE_OUTPUT}")
endif()

get_filename_component(qt_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
find_program(HIASM_PROJECT_NINJA NAMES ninja HINTS "${qt_prefix}/../../Tools/Ninja")
target_compile_definitions(hiasm PRIVATE
    HIASM_SOURCE_PACKS="${PROJECT_SOURCE_DIR}/packs"
    HIASM_BUILD_QT_PREFIX="${qt_prefix}"
    HIASM_BUILD_CMAKE="${CMAKE_COMMAND}"
    HIASM_BUILD_COMPILER="${CMAKE_CXX_COMPILER}"
    HIASM_BUILD_NINJA="${HIASM_PROJECT_NINJA}")

qt_add_library(hiasm-core-qt SHARED core_widgets.cpp core_widgets.h)
target_include_directories(hiasm-core-qt PRIVATE "${PROJECT_SOURCE_DIR}/packs/cpp/qt")
target_link_libraries(hiasm-core-qt PRIVATE Qt6::Widgets)
if(WIN32)
    set_target_properties(hiasm-core-qt PROPERTIES PREFIX "")
endif()
qt_add_translations(TARGETS hiasm
    SOURCE_TARGETS hiasm-project-dialog hiasm-qt-window
    TS_FILES "${PROJECT_SOURCE_DIR}/translations/hiasm_ru.ts"
    RESOURCE_PREFIX "/i18n")
if(WIN32)
    set(hiasm_app_dir .)
else()
    set(hiasm_app_dir bin)
endif()
install(TARGETS hiasm hiasm-core-qt
    RUNTIME DESTINATION ${hiasm_app_dir} LIBRARY DESTINATION ${hiasm_app_dir})
if(UNIX)
    if(APPLE)
        set(qt_loader_dir "@loader_path")
    else()
        set(qt_loader_dir "$ORIGIN")
    endif()
    set_property(TARGET hiasm hiasm-core-qt APPEND PROPERTY INSTALL_RPATH
        "${qt_loader_dir}/../packs/cpp/compiler/qt6/lib")
endif()
if(TARGET hiasm4_cgbridge)
    install(PROGRAMS "${CGBRIDGE_OUTPUT}" DESTINATION ${hiasm_app_dir})
endif()
if(WIN32)
    find_program(HIASM_WINDEPLOYQT NAMES windeployqt
        PATHS "${Qt6_DIR}/../../../bin" NO_DEFAULT_PATH REQUIRED)
    set(deploy_options --no-translations --include-plugins qoffscreen --skip-plugin-types sqldrivers)
    add_custom_command(TARGET hiasm POST_BUILD
        COMMAND "${HIASM_WINDEPLOYQT}" ${deploy_options} "$<TARGET_FILE:hiasm>"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:hiasm>/sqldrivers"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:Qt6::QSQLiteDriverPlugin>"
            "$<TARGET_FILE_DIR:hiasm>/sqldrivers"
        VERBATIM)
    install(CODE "
        execute_process(COMMAND \"${HIASM_WINDEPLOYQT}\" ${deploy_options}
            \"\${CMAKE_INSTALL_PREFIX}/hiasm.exe\"
            COMMAND_ERROR_IS_FATAL ANY)")
    install(FILES "$<TARGET_FILE:Qt6::QSQLiteDriverPlugin>" DESTINATION sqldrivers)
    if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        # windeployqt 6.9 leaves out the LLVM-MinGW runtime DLLs.
        get_filename_component(HIASM_QT_COMPILER_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set(llvm_runtime "${HIASM_QT_COMPILER_BIN}/libc++.dll" "${HIASM_QT_COMPILER_BIN}/libunwind.dll")
        add_custom_command(TARGET hiasm POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            ${llvm_runtime} "$<TARGET_FILE_DIR:hiasm>" VERBATIM)
        install(FILES ${llvm_runtime} DESTINATION ${hiasm_app_dir})
    endif()
endif()

if(BUILD_TESTING)
    if(WIN32)
        add_executable(qt_example_build_windows_test "${PROJECT_SOURCE_DIR}/tests/qt_example_build_windows_test.cpp"
            example_build_windows.cpp)
        target_include_directories(qt_example_build_windows_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        target_link_libraries(qt_example_build_windows_test PRIVATE Qt6::Core ole32 shell32 uuid advapi32)
        add_test(NAME qt_example_build_windows COMMAND qt_example_build_windows_test)
    endif()
    qt_add_executable(qt_core_image_test "${PROJECT_SOURCE_DIR}/tests/qt_core_image_test.cpp")
    target_include_directories(qt_core_image_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(qt_core_image_test PRIVATE Qt6::Widgets)
    add_dependencies(qt_core_image_test hiasm-core-qt)
    add_test(NAME qt_core_image COMMAND qt_core_image_test $<TARGET_FILE:hiasm-core-qt>)
    add_test(NAME qt_core_expander COMMAND qt_core_image_test $<TARGET_FILE:hiasm-core-qt> expander)
    add_test(NAME qt_core_sdkedit COMMAND qt_core_image_test $<TARGET_FILE:hiasm-core-qt> sdkedit)
    add_test(NAME qt_core_layout COMMAND qt_core_image_test $<TARGET_FILE:hiasm-core-qt> layout)
    add_test(NAME qt_main_window COMMAND hiasm --check)
    add_test(NAME qt_main_window_scheme COMMAND hiasm --check
        "${PROJECT_SOURCE_DIR}/packs/_base/example/tutorial/Index.sha")
    find_package(Qt6 6.9 REQUIRED COMPONENTS Test)
    qt_add_executable(qt_main_dialogs_test "${PROJECT_SOURCE_DIR}/tests/qt_main_dialogs_test.cpp")
    qt_add_executable(qt_mcp_ide_test "${PROJECT_SOURCE_DIR}/tests/qt_mcp_ide_test.cpp")
    target_link_libraries(qt_mcp_ide_test PRIVATE hiasm-qt-window)
    add_dependencies(qt_mcp_ide_test hiasm)
    add_test(NAME qt_mcp_ide COMMAND qt_mcp_ide_test)
    set_tests_properties(qt_mcp_ide PROPERTIES TIMEOUT 80 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME qt_mcp_authoring COMMAND qt_mcp_ide_test --authoring)
    set_tests_properties(qt_mcp_authoring PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    target_include_directories(qt_main_dialogs_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(qt_main_dialogs_test PRIVATE hiasm-qt-window Qt6::Test)
    add_test(NAME qt_main_dialogs COMMAND qt_main_dialogs_test)
    add_test(NAME qt_path_properties COMMAND qt_main_dialogs_test --path-properties)
    add_test(NAME qt_tools_menu COMMAND qt_main_dialogs_test --tools)
    add_test(NAME qt_quick_panels COMMAND qt_main_dialogs_test --quick-panels)
    qt_add_executable(qt_scheme_editor_test "${PROJECT_SOURCE_DIR}/tests/qt_scheme_editor_test.cpp")
    target_include_directories(qt_scheme_editor_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(qt_scheme_editor_test PRIVATE hiasm-qt-window)
    add_test(NAME qt_scheme_editor COMMAND qt_scheme_editor_test
        "${PROJECT_SOURCE_DIR}/packs/_base/example/tutorial/Index.sha")
    qt_add_executable(qt_form_editor_test "${PROJECT_SOURCE_DIR}/tests/qt_form_editor_test.cpp")
    target_include_directories(qt_form_editor_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(qt_form_editor_test PRIVATE hiasm-qt-window)
    add_test(NAME qt_form_editor COMMAND qt_form_editor_test "${PROJECT_SOURCE_DIR}/packs/cpp/new/QtForm.sha")
    add_test(NAME qt_floating_form COMMAND qt_form_editor_test --floating)
    add_test(NAME qt_form_hierarchy COMMAND qt_form_editor_test --hierarchy
        "${PROJECT_SOURCE_DIR}/packs/cpp/example/Widgets/Notepad.sha")
    qt_add_executable(qt_external_form_test "${PROJECT_SOURCE_DIR}/tests/qt_external_form_test.cpp")
    target_include_directories(qt_external_form_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(qt_external_form_test PRIVATE hiasm-qt-window)
    add_test(NAME qt_external_form COMMAND qt_external_form_test "${PROJECT_SOURCE_DIR}/packs/cpp")
    set(qt_tests qt_form_hierarchy qt_form_editor qt_floating_form qt_main_window qt_main_window_scheme qt_main_dialogs qt_path_properties qt_tools_menu qt_quick_panels qt_scheme_editor
        qt_core_image qt_core_expander qt_core_sdkedit qt_core_layout qt_external_form)
    set_tests_properties(${qt_tests} PROPERTIES TIMEOUT 15
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(qt_project_build_test "${PROJECT_SOURCE_DIR}/tests/qt_project_build_test.cpp")
    target_include_directories(qt_project_build_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(qt_project_build_test PRIVATE hiasm-qt-window)
    add_dependencies(qt_project_build_test hiasm)
    add_test(NAME qt_build_console COMMAND qt_project_build_test "${PROJECT_SOURCE_DIR}/packs/cpp/example/hello.sha" console)
    add_test(NAME qt_build_draft COMMAND qt_project_build_test "${PROJECT_SOURCE_DIR}/packs/cpp/example/hello.sha" draft)
    add_test(NAME qt_build_form COMMAND qt_project_build_test "${PROJECT_SOURCE_DIR}/packs/cpp/new/QtForm.sha" gui)
    add_test(NAME qt_build_core COMMAND qt_project_build_test "${PROJECT_SOURCE_DIR}/packs/_base/new/hcTplForm.sha" core)
    add_test(NAME qt_build_debug COMMAND qt_project_build_test "${PROJECT_SOURCE_DIR}/packs/cpp/new/QtForm.sha" debug)
    if(TARGET hiasm4_cgbridge)
        set(HIASM4_TEST_ROOT "" CACHE PATH "HiAsm 4 installation used by the Qt legacy build test")
        add_executable(qt_legacy_build_test "${PROJECT_SOURCE_DIR}/tests/qt_legacy_build_test.cpp")
        target_include_directories(qt_legacy_build_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        target_link_libraries(qt_legacy_build_test PRIVATE hiasm-qt-window user32)
        add_dependencies(qt_legacy_build_test hiasm)
        add_test(NAME qt_legacy_build COMMAND qt_legacy_build_test "$<TARGET_FILE:hiasm>" "${HIASM4_TEST_ROOT}")
        add_test(NAME qt_legacy_web COMMAND qt_legacy_build_test "$<TARGET_FILE:hiasm>" "${HIASM4_TEST_ROOT}" --web)
        set_tests_properties(qt_legacy_build qt_legacy_web PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        list(APPEND qt_tests qt_legacy_build qt_legacy_web)
    endif()
    set_tests_properties(qt_build_console qt_build_draft qt_build_form qt_build_core qt_build_debug PROPERTIES TIMEOUT 100 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    list(APPEND qt_tests qt_build_console qt_build_draft qt_build_form qt_build_core qt_build_debug)
    if(WIN32)
        add_test(NAME qt_native_form_frames COMMAND qt_form_editor_test --native-frames)
        set_tests_properties(qt_native_form_frames PROPERTIES TIMEOUT 15 ENVIRONMENT "QT_QPA_PLATFORM=windows")
        list(APPEND qt_tests qt_native_form_frames)
        set_property(TEST ${qt_tests} PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
endif()
