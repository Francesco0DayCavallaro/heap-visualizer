cmake_minimum_required(VERSION 3.16)
project(heapviz VERSION 0.1.0 LANGUAGES C)

# C standard
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Default build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Compiler warnings
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(COMMON_WARNING_FLAGS "-Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wconversion -Wsign-conversion")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${COMMON_WARNING_FLAGS}")
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -g -O0 -fsanitize=address -fno-omit-frame-pointer")
        set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -fsanitize=address")
    else()
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -pipe")
    endif()
endif()

# Platform detection
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(HEAPVIZ_LINUX 1)
    add_definitions(-D_GNU_SOURCE)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    set(HEAPVIZ_WINDOWS 1)
    add_definitions(-D_CRT_SECURE_NO_WARNINGS)
else()
    message(WARNING "heapviz is designed for Linux. Building on ${CMAKE_SYSTEM_NAME} may not work.")
endif()

# Find dependencies (Linux only)
if(HEAPVIZ_LINUX)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBDW REQUIRED libdw)
    pkg_check_modules(LIBELF REQUIRED libelf)
    pkg_check_modules(LIBDWFL REQUIRED libdwfl)

    # Check for libbfd (optional, for symbol resolution)
    find_library(BFD bfd)
    if(BFD)
        set(HAVE_BFD 1)
        list(APPEND HEAPVIZ_LIBS ${BFD})
    endif()

    set(HEAPVIZ_LIBS ${HEAPVIZ_LIBS} ${LIBDW_LIBRARIES} ${LIBELF_LIBRARIES} ${LIBDWFL_LIBRARIES} dl pthread)
    include_directories(${LIBDW_INCLUDE_DIRS} ${LIBELF_INCLUDE_DIRS} ${LIBDWFL_INCLUDE_DIRS})
endif()

# Headers
set(HEAPVIZ_HEADERS
    include/heapviz.h
)

# Sources
set(HEAPVIZ_SOURCES
    src/core.c
    src/dwarf.c
    src/vmcore.c
    src/glibc/arena.c
    src/jemalloc/arena.c
    src/slab/cache.c
    src/stats.c
    src/output/json.c
    src/output/graphml.c
    src/output/summary.c
)

# Shared library
add_library(heapviz SHARED ${HEAPVIZ_SOURCES})
target_include_directories(heapviz PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_definitions(heapviz PRIVATE HEAPVIZ_BUILD_SHARED)
if(HEAPVIZ_LINUX)
    target_link_libraries(heapviz PUBLIC ${HEAPVIZ_LIBS})
endif()

set_target_properties(heapviz PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION 0
    POSITION_INDEPENDENT_CODE ON
)

# Static library
add_library(heapviz_static STATIC ${HEAPVIZ_SOURCES})
target_include_directories(heapviz_static PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_definitions(heapviz_static PRIVATE HEAPVIZ_STATIC)
if(HEAPVIZ_LINUX)
    target_link_libraries(heapviz_static PUBLIC ${HEAPVIZ_LIBS})
endif()

# CLI tool
add_executable(heapviz_cli src/cli.c)
target_link_libraries(heapviz_cli heapviz)

# Tests
enable_testing()

add_executable(test_heap_states test/test_heap_states.c)
target_link_libraries(test_heap_states heapviz)

# Test validation script
add_test(NAME basic_arena
    COMMAND test_heap_states basic_arena
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    TIMEOUT 30
)

add_test(NAME thread_arenas
    COMMAND test_heap_states thread_arenas
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    TIMEOUT 60
)

add_test(NAME mmap_regions
    COMMAND test_heap_states mmap_regions
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    TIMEOUT 30
)

# Installation
install(TARGETS heapviz heapviz_static
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(TARGETS heapviz_cli
    RUNTIME DESTINATION bin
)

install(FILES ${HEAPVIZ_HEADERS}
    DESTINATION include
)

# Package config
include(CMakePackageConfigHelpers)
configure_package_config_file(
    cmake/heapviz-config.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/heapviz-config.cmake
    INSTALL_DESTINATION lib/cmake/heapviz
)

install(FILES ${CMAKE_CURRENT_BINARY_DIR}/heapviz-config.cmake
    DESTINATION lib/cmake/heapviz
)

# Development targets
add_custom_target(format
    COMMAND clang-format -i ${HEAPVIZ_HEADERS} ${HEAPVIZ_SOURCES} src/cli.c test/test_heap_states.c
    COMMENT "Formatting source files"
)

add_custom_target(check
    COMMAND cppcheck --enable=all --std=c11 -Iinclude src/ test/
    COMMENT "Static analysis"
)

# Documentation
find_package(Doxygen)
if(DOXYGEN_FOUND)
    configure_file(Doxyfile.in Doxyfile @ONLY)
    add_custom_target(doc
        COMMAND ${DOXYGEN_EXECUTABLE} ${CMAKE_CURRENT_BINARY_DIR}/Doxyfile
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Generating API documentation"
    )
endif()