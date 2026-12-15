# A program outside the source tree, built against an installed LoupeMediaBox (find_package).
cmake_minimum_required(VERSION 3.21)
project(lmb_install_consumer LANGUAGES C CXX)
# (no CMAKE_CXX_STANDARD here: the imported targets must bring C++20 themselves)
option(WITH_QT6 "Also build against the Qt 6 widget" OFF)

if(WITH_QT6)
    find_package(LoupeMediaBox ${EXPECTED_VERSION} EXACT REQUIRED COMPONENTS qt6)
else()
    find_package(LoupeMediaBox ${EXPECTED_VERSION} EXACT REQUIRED)
    if(TARGET LoupeMediaBox::qt6)
        message(FATAL_ERROR "the qt6 component was loaded without being asked for")
    endif()
endif()

add_executable(core_consumer core_main.cpp)
target_link_libraries(core_consumer PRIVATE LoupeMediaBox::core)
target_compile_definitions(core_consumer PRIVATE EXPECTED_VERSION="${EXPECTED_VERSION}")

add_executable(c_consumer c_main.c)
target_link_libraries(c_consumer PRIVATE LoupeMediaBox::core)

if(WITH_QT6)
    add_executable(qt_consumer qt_main.cpp)
    target_link_libraries(qt_consumer PRIVATE LoupeMediaBox::qt6)
endif()
