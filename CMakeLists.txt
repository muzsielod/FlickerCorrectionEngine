cmake_minimum_required(VERSION 3.21)

project(FlickerCorrectionEngine
    VERSION 0.1.0
    DESCRIPTION "Conservative horizontal flicker banding correction for photographs"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs)

add_library(flicker_core
    src/flicker_correction.cpp
)
add_library(FlickerCorrectionEngine::core ALIAS flicker_core)

target_include_directories(flicker_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
        ${OpenCV_INCLUDE_DIRS}
)

target_link_libraries(flicker_core PUBLIC ${OpenCV_LIBS})

if(MSVC)
    target_compile_options(flicker_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(flicker_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(flicker-correct
    app/main.cpp
)
target_link_libraries(flicker-correct PRIVATE FlickerCorrectionEngine::core)

include(CTest)
if(BUILD_TESTING)
    add_executable(flicker_core_tests
        tests/flicker_correction_tests.cpp
    )
    target_link_libraries(flicker_core_tests PRIVATE FlickerCorrectionEngine::core)
    add_test(NAME flicker_core_tests COMMAND flicker_core_tests)
endif()
