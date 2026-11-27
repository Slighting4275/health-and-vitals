cmake_minimum_required(VERSION 3.24)
project(health-vitals VERSION 4.0.0 LANGUAGES CXX)

# Release builds use Fil-C (fil++) and a Qt built with it; see README.md.
# Any C++20 compiler with Qt 6.8+ also works for development.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(HV_BUILD_TESTS "Build unit tests" ON)
option(HV_REQUIRE_FILC "Fail unless the compiler is Fil-C" OFF)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Sql Network DBus)

include(CheckCXXSourceCompiles)
check_cxx_source_compiles("#ifndef __FILC__\n#error not Fil-C\n#endif\nint main(){return 0;}" HV_IS_FILC)
if(HV_REQUIRE_FILC AND NOT HV_IS_FILC)
    message(FATAL_ERROR "HV_REQUIRE_FILC is ON but ${CMAKE_CXX_COMPILER} is not Fil-C")
endif()
message(STATUS "Health & Vitals: Fil-C compiler = ${HV_IS_FILC}")

add_compile_options(-Wall -Wextra -Wno-unused-parameter)
add_compile_definitions(HV_VERSION="${PROJECT_VERSION}")

add_library(hv_core STATIC
    src/core/reading.cpp
    src/core/vitals.cpp
    src/core/database.cpp
    src/core/paths.cpp
    src/core/reminders.cpp
    src/ble/codec.cpp
    src/ble/devices.cpp
)
target_include_directories(hv_core PUBLIC src)
target_link_libraries(hv_core PUBLIC Qt6::Core Qt6::Sql)

add_library(hv_ui STATIC
    src/ble/bluez.cpp
    src/ble/sync.cpp
    src/ble/coordinator.cpp
    src/cloud/healthsync.cpp
    src/ui/theme.cpp
    src/ui/widgets.cpp
    src/ui/charts.cpp
    src/ui/logdialog.cpp
    src/ui/dashboard.cpp
    src/ui/history.cpp
    src/ui/details.cpp
    src/ui/trends.cpp
    src/ui/devices.cpp
    src/ui/care.cpp
    src/ui/settings.cpp
    src/ui/mainwindow.cpp
)
target_link_libraries(hv_ui PUBLIC hv_core Qt6::Widgets Qt6::Network Qt6::DBus)
target_compile_definitions(hv_ui PRIVATE HV_SOURCE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")

get_target_property(HV_QT_CORE_TYPE Qt6::Core TYPE)
if((HV_QT_CORE_TYPE STREQUAL "STATIC_LIBRARY" OR HV_IS_FILC) AND NOT CMAKE_JOB_POOL_LINK)
    # Linking static Qt6 (especially with Fil-C's ld.bfd) uses several GB of RAM
    # per link job. Serialize executable links under Ninja so parallel builds
    # cannot OOM-crash the machine.
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS hv_link=1)
    set(CMAKE_JOB_POOL_LINK hv_link)
endif()

add_executable(health-vitals src/main.cpp)
target_link_libraries(health-vitals PRIVATE hv_ui)

if(HV_QT_CORE_TYPE STREQUAL "STATIC_LIBRARY")
    # Static (Fil-C) Qt: link the X11 and offscreen platforms and the SQLite driver in.
    set(HV_STATIC_PLUGINS Qt6::QXcbIntegrationPlugin Qt6::QOffscreenIntegrationPlugin Qt6::QSQLiteDriverPlugin)
    qt_import_plugins(health-vitals INCLUDE ${HV_STATIC_PLUGINS})
endif()

include(GNUInstallDirs)
install(TARGETS health-vitals RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY assets/ DESTINATION ${CMAKE_INSTALL_DATADIR}/health-vitals/assets)
install(FILES packaging/health-vitals.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES assets/health_vitals_icon.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
        RENAME health-vitals.png)

if(HV_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    foreach(name vitals codec database reminders theme sync bluetooth healthsync gui)
        add_executable(test_${name} tests/test_${name}.cpp)
        target_link_libraries(test_${name} PRIVATE hv_ui Qt6::Test)
        if(HV_QT_CORE_TYPE STREQUAL "STATIC_LIBRARY")
            # Tests run on the offscreen platform and use SQLite, so they need
            # the same static plugins as the app.
            qt_import_plugins(test_${name} INCLUDE ${HV_STATIC_PLUGINS})
        endif()
        add_test(NAME ${name} COMMAND test_${name})
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endforeach()
endif()
