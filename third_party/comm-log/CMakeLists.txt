cmake_minimum_required(VERSION 3.16)
project(comm-log LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Find required libraries
find_package(Threads REQUIRED)

# Check for execinfo header for backtrace support
include(CheckIncludeFile)
check_include_file(execinfo.h COMM_LOG_HAVE_EXECINFO)

# Define source files
set(COMM_LOG_SOURCES
    src/async_dispatcher.cpp
    src/comm_log_api.cpp
    src/file_catalog.cpp
    src/file_sink.cpp
    src/formatter_text.cpp
    src/fs_util.cpp
    src/logger_facade.cpp
    src/retention_policy.cpp
    src/time_util.cpp
    src/backtrace.cpp
)

# Create static library
add_library(comm_log STATIC ${COMM_LOG_SOURCES})

# Set properties and link dependencies
target_link_libraries(comm_log PRIVATE Threads::Threads)

# Include directories
target_include_directories(comm_log PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# Platform-specific settings for backtrace support
if(COMM_LOG_HAVE_EXECINFO)
    target_compile_definitions(comm_log PRIVATE COMM_LOG_HAVE_EXECINFO=1)
    target_link_libraries(comm_log PRIVATE ${CMAKE_DL_LIBS})
    # Add -rdynamic to interface so dependents inherit it
    target_link_options(comm_log INTERFACE -rdynamic)
endif()

# Set library properties
set_target_properties(comm_log PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)
