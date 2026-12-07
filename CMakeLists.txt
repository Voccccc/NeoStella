cmake_minimum_required(VERSION 3.16)
project(NeoStella LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Threads REQUIRED)
add_library(neostella_core STATIC src/machine.cpp src/chess.cpp)
target_include_directories(neostella_core PUBLIC src)
add_executable(neostella src/main.cpp)
target_link_libraries(neostella PRIVATE Threads::Threads neostella_core)
if(WIN32)
    enable_language(RC)
    target_sources(neostella PRIVATE assets/neostella.rc)
    target_include_directories(neostella PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_property(SOURCE assets/neostella.rc APPEND PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/neostella.ico")
endif()
install(TARGETS neostella RUNTIME DESTINATION bin)
set(NEOSTELLA_ROM "${CMAKE_CURRENT_SOURCE_DIR}/video_chess/Video Chess.bin"
    CACHE FILEPATH "Local ROM used to generate the native C++ backend")
if(EXISTS "${NEOSTELLA_ROM}")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(native "${CMAKE_CURRENT_BINARY_DIR}/native.generated.inc")
    add_custom_command(OUTPUT "${native}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/translate.py"
                "${NEOSTELLA_ROM}" --native "${native}"
        DEPENDS "${NEOSTELLA_ROM}" tools/translate.py src/opcodes.inc
        VERBATIM)
    target_sources(neostella_core PRIVATE "${native}")
    target_include_directories(neostella_core PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(neostella_core PRIVATE NEOSTELLA_NATIVE=1)
endif()
include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(NEOSTELLA_TEST_ROM "${NEOSTELLA_ROM}"
        CACHE FILEPATH "Local ROM for regression tests")
    add_test(NAME cartridge
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/regression.py"
                "$<TARGET_FILE:neostella>" "${NEOSTELLA_TEST_ROM}")
    set_tests_properties(cartridge PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)
    add_executable(machine_test tests/machine.cpp)
    target_link_libraries(machine_test PRIVATE neostella_core)
    add_test(NAME machine COMMAND machine_test "${NEOSTELLA_TEST_ROM}")
    set_tests_properties(machine PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)
    if(EXISTS "${NEOSTELLA_ROM}")
        add_test(NAME differential
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/regression.py"
                    "$<TARGET_FILE:neostella>" "${NEOSTELLA_TEST_ROM}" --differential)
        set_tests_properties(differential PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
    endif()
endif()
