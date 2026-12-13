cmake_minimum_required(VERSION 3.13)
project(riplib_consumer_smoke LANGUAGES C CXX)

# Exercise both supported integration paths from outside the library build.
if(RIPLIB_SOURCE_DIR)
    add_subdirectory("${RIPLIB_SOURCE_DIR}" riplib EXCLUDE_FROM_ALL)
else()
    # Earlier 3.x consumers must still resolve a newer compatible package.
    find_package(riplib 3.0 CONFIG REQUIRED)
    # This smoke test also uses the sized decoder introduced in 3.1.
    find_package(riplib 3.1 CONFIG REQUIRED)
endif()
add_executable(consumer main.cpp platform.c)
target_link_libraries(consumer PRIVATE riplib::riplib)
enable_testing()
add_test(NAME consumer_smoke COMMAND consumer)
