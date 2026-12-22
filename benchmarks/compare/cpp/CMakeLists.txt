cmake_minimum_required(VERSION 3.18...4.4)
project(tomlplusplus_compare VERSION 1.0.0 LANGUAGES C CXX)

# compare.py sets these
set(SOURCE "" CACHE STRING "Source file of the program")
set(LIBRARY_URL "" CACHE STRING "Source archive of the library")
set(LIBRARY_SOURCES "" CACHE STRING "Files in the archive to compile")
set(LIBRARY_INCLUDE_DIR "" CACHE PATH "Include directory of a library that is already on disk")

file(WRITE "${CMAKE_BINARY_DIR}/compiler.txt" "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")

add_executable(benchmark "${SOURCE}")
target_compile_features(benchmark PRIVATE cxx_std_17)
# the alignment of a hot function can change a timing by 10%
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
  target_compile_options(benchmark PRIVATE -falign-functions=64)
endif()

if(LIBRARY_INCLUDE_DIR)
  target_include_directories(benchmark PRIVATE "${LIBRARY_INCLUDE_DIR}")
endif()

if(LIBRARY_URL)
  include(FetchContent)
  # cmake skips the CMakeLists.txt in the archive because this subdirectory doesn't exist
  FetchContent_Declare(library URL "${LIBRARY_URL}" SOURCE_SUBDIR unused)
  FetchContent_MakeAvailable(library)
  target_include_directories(benchmark PRIVATE "${library_SOURCE_DIR}/include" "${library_SOURCE_DIR}/src")
  foreach(file IN LISTS LIBRARY_SOURCES)
    target_sources(benchmark PRIVATE "${library_SOURCE_DIR}/${file}")
  endforeach()
endif()
