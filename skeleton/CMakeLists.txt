cmake_minimum_required(VERSION 3.24)
project(caramel_app LANGUAGES CXX)
find_package(Caramel 0.1 CONFIG REQUIRED PATHS "@CARAMEL_PACKAGE_DIR@")
file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS app/*.cpp bootstrap/*.cpp routes/*.cpp)
add_executable(caramel-app ${APP_SOURCES})
target_link_libraries(caramel-app PRIVATE Caramel::caramel)
target_include_directories(caramel-app PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

# <<caramel-packages>>
# <</caramel-packages>>

# Tests — add test files here or run: caramel make:test <Name>
include(CTest)
if(BUILD_TESTING)
  file(GLOB TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
  foreach(TEST_SRC ${TEST_SOURCES})
    get_filename_component(TEST_NAME ${TEST_SRC} NAME_WE)
    add_executable(${TEST_NAME} ${TEST_SRC})
    target_link_libraries(${TEST_NAME} PRIVATE Caramel::caramel)
    target_include_directories(${TEST_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME})
  endforeach()
endif()
