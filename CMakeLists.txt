cmake_minimum_required(VERSION 3.16)

project(ConceptUrbanChain VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(uc_core
    src/core/map.cpp
    src/core/line.cpp
    src/core/network.cpp
    src/core/spline.cpp
    src/io/map_io.cpp
    src/io/line_io.cpp
    src/nav/router.cpp
    src/edit/editor.cpp
)

target_include_directories(uc_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

add_library(uc_plan STATIC
    src/plan/weights.cpp
    src/plan/demand.cpp
    src/plan/evaluator.cpp
    src/plan/search.cpp
    src/plan/audit.cpp
    src/plan/corridor.cpp
    src/plan/facade.cpp
)
target_link_libraries(uc_plan PUBLIC uc_core)

add_library(uc_v5 STATIC
    src/v5/json.cpp
    src/v5/city_directory.cpp
    src/v5/city_io.cpp
    src/v5/city_session.cpp
    src/v5/recovery_drafts.cpp
    src/v5/city_package.cpp
    src/v5/aes.cpp
    src/v5/export_file.cpp
    src/v5/package.cpp
)
target_link_libraries(uc_v5 PUBLIC uc_core)
if(WIN32)
    target_link_libraries(uc_v5 PRIVATE cabinet)
    if(MINGW)
        # The compression API declarations require the Windows 8 SDK level.
        target_compile_definitions(uc_v5 PRIVATE _WIN32_WINNT=0x0602)
    endif()
endif()

add_library(uc_scene STATIC
    src/scene/scene_builder.cpp
    src/scene/canvas_controller.cpp
    src/scene/scene_json.cpp
)
target_link_libraries(uc_scene PUBLIC uc_core)

add_executable(uc_city_export tools/uc_city_export.cpp)
target_link_libraries(uc_city_export PRIVATE uc_v5)

add_executable(uc_sidecar tools/uc_sidecar.cpp)
target_link_libraries(uc_sidecar PRIVATE uc_plan uc_v5 uc_scene uc_core)

add_executable(plan_lab tools/plan_lab.cpp)
target_link_libraries(plan_lab PRIVATE uc_plan uc_scene)

option(UC_BUILD_GUI "Build the Qt Widgets GUI" ON)
if(UC_BUILD_GUI)
    find_package(Qt6 QUIET COMPONENTS Widgets)
    if(Qt6_FOUND)
        set(CMAKE_AUTOMOC ON)

        add_library(uc_ui STATIC
            src/ui/language.cpp
            src/ui/main_window.cpp
            src/ui/map_view.cpp
            src/ui/map_scene.cpp
            src/ui/qt_scene_renderer.cpp
            src/ui/line_dialog.cpp
            src/ui/transfer_dialog.cpp
        )
        target_link_libraries(uc_ui PUBLIC uc_core uc_scene Qt6::Widgets)

        add_executable(urbanchain WIN32 src/ui/main.cpp)
        target_link_libraries(urbanchain PRIVATE uc_ui)

        get_filename_component(_qt_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
        find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_prefix}/bin")
        function(uc_deploy_qt target)
            if(WINDEPLOYQT_EXECUTABLE)
                add_custom_command(TARGET ${target} POST_BUILD
                    COMMAND "${WINDEPLOYQT_EXECUTABLE}" --no-translations --no-opengl-sw
                            "$<TARGET_FILE:${target}>"
                    COMMENT "Deploying Qt runtime for ${target}")
            endif()
        endfunction()
        uc_deploy_qt(urbanchain)

        set(_qt_zh_qm "${_qt_prefix}/translations/qtbase_zh_CN.qm")
        if(EXISTS "${_qt_zh_qm}")
            add_custom_command(TARGET urbanchain POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory
                        "$<TARGET_FILE_DIR:urbanchain>/translations"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_qt_zh_qm}"
                        "$<TARGET_FILE_DIR:urbanchain>/translations/qtbase_zh_CN.qm"
                COMMENT "Copying Qt Chinese translations")
        endif()

        find_package(Qt6 QUIET COMPONENTS Test)
        if(Qt6Test_FOUND)
            add_executable(uc_ui_tests tests/ui_smoke.cpp)
            target_link_libraries(uc_ui_tests PRIVATE uc_ui Qt6::Test)
            add_dependencies(uc_ui_tests urbanchain)
            uc_deploy_qt(uc_ui_tests)
        endif()
    else()
        message(WARNING "Qt6 not found; set CMAKE_PREFIX_PATH to the Qt msvc2022_64 directory.")
    endif()
endif()

enable_testing()

add_executable(uc_tests tests/test_main.cpp)
target_link_libraries(uc_tests PRIVATE uc_core)
add_test(NAME uc_tests COMMAND uc_tests)

add_executable(uc_scene_tests tests/scene_tests.cpp)
target_link_libraries(uc_scene_tests PRIVATE uc_scene)
add_test(NAME uc_scene_tests COMMAND uc_scene_tests)

add_executable(uc_v5_tests tests/v5_tests.cpp)
target_link_libraries(uc_v5_tests PRIVATE uc_v5)
add_test(NAME uc_v5_tests COMMAND uc_v5_tests)

add_executable(uc_nav_tests tests/nav_tests.cpp)
target_link_libraries(uc_nav_tests PRIVATE uc_core)
add_test(NAME uc_nav_tests COMMAND uc_nav_tests)

add_executable(uc_plan_tests tests/plan_tests.cpp)
target_link_libraries(uc_plan_tests PRIVATE uc_plan)
add_test(NAME uc_plan_tests COMMAND uc_plan_tests)

find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME uc_plan_session
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/plan_session.py"
                "$<TARGET_FILE:uc_sidecar>")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_library(uc_city_rename_probe MODULE tests/city_rename_probe.cpp)
        target_link_libraries(uc_city_rename_probe PRIVATE ${CMAKE_DL_LIBS})
        set(_city_save_test_args "$<TARGET_FILE:uc_city_rename_probe>")
    endif()
    add_test(NAME uc_conflict_save
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/conflict_save.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_savepoint_history
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/savepoint_history.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_recovery_drafts
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/recovery_drafts.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_city_save
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/city_save.py"
                "$<TARGET_FILE:uc_sidecar>" ${_city_save_test_args})
    add_test(NAME uc_package_export
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/package_export.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_library_import
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/library_import.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_service_periods
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/service_periods.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_passenger_connectivity
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/passenger_connectivity.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_station_reach
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/station_reach.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_line_stops
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/line_stops.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_line_times
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/line_times.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_commute_export
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/commute_export.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_commute_comparison
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/commute_comparison.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_route_diagnostics
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/route_diagnostics.py"
                "$<TARGET_FILE:uc_sidecar>")
    add_test(NAME uc_transfer_pair
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/transfer_pair.py"
                "$<TARGET_FILE:uc_sidecar>")
endif()

if(TARGET uc_ui_tests)
    add_test(NAME uc_ui_tests COMMAND uc_ui_tests)
endif()
