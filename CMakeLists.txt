cmake_minimum_required(VERSION 3.20)
project(OSDesign)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

FetchContent_Declare(ftxui
        GIT_REPOSITORY https://github.com/ArthurSonzogni/FTXUI
        GIT_TAG v7.0.3
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(ftxui)

set(OSDESIGN_SOURCES
        src/kernel/core/CLOCK.cpp
        src/kernel/core/CPU.cpp
        src/kernel/core/Core.cpp
        src/kernel/core/IO.cpp
        src/kernel/memory/Dram.cpp
        src/kernel/process/Dispatcher.cpp
        src/kernel/process/FCB.cpp
        src/kernel/process/Process.cpp
        src/kernel/process/ThreadScheduler.cpp
        src/kernel/program/Instruction.cpp
        include/kernel/fs/FileSystem.h
        src/kernel/disk/Disk.cpp
        include/kernel/disk/Disk.h
        src/kernel/fs/FileSystem.cpp
)

add_library(osdesign_modules STATIC
        src/kernel/ipc/IpcManager.cpp
        src/kernel/memory/MemoryManager.cpp
        src/kernel/resource/ResourceManager.cpp
)
target_include_directories(osdesign_modules PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

add_library(osdesign_kernel STATIC ${OSDESIGN_SOURCES})
target_include_directories(osdesign_kernel PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(osdesign_kernel PUBLIC
        OSDESIGN_DISK_DIR="${CMAKE_CURRENT_SOURCE_DIR}/disk")
target_link_libraries(osdesign_kernel PUBLIC osdesign_modules)

add_library(osdesign_interface STATIC
        src/interface/ActivityMonitorView.cpp
        src/interface/App.cpp
        src/interface/FileExplorerView.cpp
        src/interface/FileModel.cpp
        src/interface/ModuleCommands.cpp
        src/scenarios/ModuleDemo.cpp
        src/interface/Model.cpp
        src/interface/KernelSession.cpp
        src/interface/TerminalView.cpp
        src/interface/Theme.cpp
)
target_include_directories(osdesign_interface PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(osdesign_interface PUBLIC osdesign_kernel ftxui::ftxui)
target_compile_definitions(osdesign_interface PRIVATE
        OSDESIGN_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples")

add_executable(OSDesign main.cpp src/scenarios/Demo.cpp)
target_link_libraries(OSDesign PRIVATE osdesign_interface)

target_include_directories(OSDesign PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_definitions(OSDesign PRIVATE
        OSDESIGN_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples"
)

include(CTest)
if(BUILD_TESTING)
    foreach(test_name IN ITEMS InstructionTests CPUTests CoreTests FileSystemTests DiskTests)
        add_executable(${test_name} tests/${test_name}.cpp)
        target_include_directories(${test_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
        target_link_libraries(${test_name} PRIVATE osdesign_kernel)
        add_test(NAME ${test_name} COMMAND ${test_name})
    endforeach()
    add_executable(ModuleTests tests/ModuleTests.cpp)
    target_link_libraries(ModuleTests PRIVATE osdesign_modules)
    add_test(NAME ModuleTests COMMAND ModuleTests)

    add_executable(FTXUITests tests/FTXUITests.cpp)
    target_link_libraries(FTXUITests PRIVATE ftxui::ftxui)
    add_test(NAME FTXUITests COMMAND FTXUITests)

    add_executable(InterfaceTests tests/InterfaceTests.cpp)
    target_link_libraries(InterfaceTests PRIVATE osdesign_interface)
    add_test(NAME InterfaceTests COMMAND InterfaceTests)

    add_executable(KernelSessionTests tests/KernelSessionTests.cpp)
    target_link_libraries(KernelSessionTests PRIVATE osdesign_interface)
    add_test(NAME KernelSessionTests COMMAND KernelSessionTests)

    add_executable(ThreadSchedulerTests tests/ThreadSchedulerTests.cpp)
    target_link_libraries(ThreadSchedulerTests PRIVATE osdesign_interface)
    add_test(NAME ThreadSchedulerTests COMMAND ThreadSchedulerTests)

    add_executable(UiModuleTests tests/UiModuleTests.cpp)
    target_link_libraries(UiModuleTests PRIVATE osdesign_interface)
    add_test(NAME UiModuleTests COMMAND UiModuleTests)

    add_test(NAME RRIntegration
            COMMAND ${CMAKE_COMMAND}
            -DOSDESIGN_EXECUTABLE=$<TARGET_FILE:OSDesign>
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/RRIntegration.cmake")
    add_test(NAME ProducerConsumerIntegration COMMAND OSDesign --producer-consumer)
    set_tests_properties(ProducerConsumerIntegration PROPERTIES TIMEOUT 90)
endif()

if(NOT CLANG_FORMAT_EXECUTABLE)
    find_program(CLANG_FORMAT_EXECUTABLE
            NAMES clang-format clang-format-22 clang-format-21 clang-format-20
            clang-format-19 clang-format-18 clang-format-17
            DOC "Path to the clang-format executable")
endif()

if(NOT CLANG_FORMAT_EXECUTABLE AND APPLE)
    execute_process(
            COMMAND xcrun --find clang-format
            OUTPUT_VARIABLE CLANG_FORMAT_FROM_XCRUN
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE CLANG_FORMAT_XCRUN_RESULT)
    if(CLANG_FORMAT_XCRUN_RESULT EQUAL 0 AND EXISTS "${CLANG_FORMAT_FROM_XCRUN}")
        set(CLANG_FORMAT_EXECUTABLE "${CLANG_FORMAT_FROM_XCRUN}"
                CACHE FILEPATH "Path to the clang-format executable" FORCE)
    endif()
endif()

file(GLOB_RECURSE FORMAT_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
list(SORT FORMAT_SOURCES)

if(NOT FORMAT_SOURCES)
    add_custom_target(format
            COMMAND ${CMAKE_COMMAND} -E echo "No C++ sources to format.")
    add_custom_target(format-check
            COMMAND ${CMAKE_COMMAND} -E echo "No C++ sources to check.")
elseif(CLANG_FORMAT_EXECUTABLE)
    add_custom_target(format
            COMMAND "${CLANG_FORMAT_EXECUTABLE}" --style=file -i ${FORMAT_SOURCES}
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            COMMENT "Formatting C++ sources with clang-format"
            VERBATIM)

    add_custom_target(format-check
            COMMAND "${CLANG_FORMAT_EXECUTABLE}" --style=file --dry-run --Werror ${FORMAT_SOURCES}
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            COMMENT "Checking C++ formatting with clang-format"
            VERBATIM)
else()
    message(WARNING
            "clang-format not found. Install it or configure with "
            "-DCLANG_FORMAT_EXECUTABLE=<path> to enable the format targets.")
    add_custom_target(format
            COMMAND ${CMAKE_COMMAND} -E echo
            "clang-format not found; install it or pass -DCLANG_FORMAT_EXECUTABLE=<path>."
            COMMAND ${CMAKE_COMMAND} -E false
            VERBATIM)
endif()
