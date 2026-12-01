cmake_minimum_required(VERSION 3.24)
project(Caramel VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(FetchContent)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)
find_package(Threads REQUIRED)
option(CARAMEL_SANITIZE "Enable address and undefined behavior sanitizers" OFF)
if(CARAMEL_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()
FetchContent_Declare(httplib
  URL https://codeload.github.com/yhirose/cpp-httplib/tar.gz/22a57ffeba9f319d529ae8a1380773eaee591678
  URL_HASH SHA256=a79791e0182eff149d727ff3dbc883e08a83bb64ff90f3abe49c5ff57fcf99d5
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE SOURCE_SUBDIR caramel-unused)
FetchContent_Declare(cli11
  URL https://codeload.github.com/CLIUtils/CLI11/tar.gz/919ce47dad39520a6e9a695d3e2d222c6920a445
  URL_HASH SHA256=3095f7b84c0d3944675f5efc2915bfea373cfb3774b08819b79ef04092e18aae
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(libuv
  URL https://codeload.github.com/libuv/libuv/tar.gz/5152db2cbfeb5582e9c27c5ea1dba2cd9e10759b
  URL_HASH SHA256=eeb2cdd529d0de964dccb479afb37427cdf001288786c51babe12c79c9cc8eac
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(CLI11_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CLI11_INSTALL OFF CACHE BOOL "" FORCE)
set(LIBUV_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(LIBUV_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LIBUV_BUILD_BENCH OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(httplib cli11 libuv)
add_library(caramel STATIC src/http.cpp)
add_library(Caramel::caramel ALIAS caramel)
target_compile_features(caramel PUBLIC cxx_std_23)
target_include_directories(caramel PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>)
target_include_directories(caramel SYSTEM PRIVATE "${httplib_SOURCE_DIR}")
target_link_libraries(caramel PUBLIC Threads::Threads)
if(CARAMEL_SANITIZE)
  target_link_options(caramel PUBLIC -fsanitize=address,undefined)
endif()
target_compile_options(caramel PRIVATE -Wall -Wextra -Wpedantic)
add_executable(caramel_cli src/console/main.cpp src/console/process.cpp src/console/serve.cpp)
set_target_properties(caramel_cli PROPERTIES OUTPUT_NAME caramel)
target_link_libraries(caramel_cli PRIVATE CLI11::CLI11 uv_a caramel)
target_compile_definitions(caramel_cli PRIVATE
  CARAMEL_BUILD_PACKAGE_DIR="${PROJECT_BINARY_DIR}"
  CARAMEL_SOURCE_SKELETON="${PROJECT_SOURCE_DIR}/skeleton")
target_compile_options(caramel_cli PRIVATE -Wall -Wextra -Wpedantic)
configure_package_config_file(cmake/CaramelConfig.cmake.in
  "${PROJECT_BINARY_DIR}/CaramelConfig.cmake" INSTALL_DESTINATION lib/cmake/Caramel)
write_basic_package_version_file("${PROJECT_BINARY_DIR}/CaramelConfigVersion.cmake"
  VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
export(TARGETS caramel NAMESPACE Caramel:: FILE "${PROJECT_BINARY_DIR}/CaramelTargets.cmake")
install(TARGETS caramel EXPORT CaramelTargets ARCHIVE DESTINATION lib)
install(TARGETS caramel_cli RUNTIME DESTINATION bin)
install(EXPORT CaramelTargets NAMESPACE Caramel:: DESTINATION lib/cmake/Caramel)
install(FILES "${PROJECT_BINARY_DIR}/CaramelConfig.cmake"
  "${PROJECT_BINARY_DIR}/CaramelConfigVersion.cmake" DESTINATION lib/cmake/Caramel)
install(DIRECTORY include/ DESTINATION include)
install(DIRECTORY skeleton/ DESTINATION share/caramel/skeleton)
install(FILES LICENSE DESTINATION share/caramel/licenses)
install(FILES "${httplib_SOURCE_DIR}/LICENSE" DESTINATION share/caramel/licenses RENAME cpp-httplib.txt)
install(FILES "${cli11_SOURCE_DIR}/LICENSE" DESTINATION share/caramel/licenses RENAME CLI11.txt)
install(FILES "${libuv_SOURCE_DIR}/LICENSE" DESTINATION share/caramel/licenses RENAME libuv.txt)
if(BUILD_TESTING)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME progress COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tests/progress.py")
  add_executable(http_unit tests/http.cpp)
  target_link_libraries(http_unit PRIVATE caramel)
  add_test(NAME http_unit COMMAND http_unit)
  add_test(NAME generated_app COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tests/generated_app.py" $<TARGET_FILE:caramel_cli>)
  set_tests_properties(generated_app PROPERTIES TIMEOUT 90)
  add_test(NAME hot_reload COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tests/hot_reload.py" $<TARGET_FILE:caramel_cli>)
  set_tests_properties(hot_reload PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
endif()
