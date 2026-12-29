# Utilized by OSSFuzz to build the harness(es) for continuous fuzz-testing
# OSSFuzz defines the following environment variables, that this target relies upon:
# CXX, CXXFLAGS, LIB_FUZZING_ENGINE, OUT
cmake_minimum_required(VERSION 3.14...4.4)

project(Fuzzer VERSION 1.0.0 LANGUAGES CXX)

include(../cmake/project-is-top-level.cmake)

if(PROJECT_IS_TOP_LEVEL)
    find_package(tomlplusplus REQUIRED)
endif()

set(fuzzers)

foreach(name IN ITEMS toml toml_float toml_at_path toml_parse_sources toml_node_api)
    add_executable(${name}_fuzzer ${name}_fuzzer.cpp)
    target_compile_definitions(${name}_fuzzer PRIVATE NDEBUG) # Do not want assertions
    list(APPEND fuzzers ${name}_fuzzer)
endforeach()

# a compiled toml++ has its own exception and feature settings
get_target_property(tomlplusplus_type tomlplusplus::tomlplusplus TYPE)
if(tomlplusplus_type STREQUAL "INTERFACE_LIBRARY")
    foreach(name IN ITEMS toml toml_parse_sources)
        add_executable(${name}_no_exceptions_fuzzer ${name}_fuzzer.cpp)
        target_compile_options(${name}_no_exceptions_fuzzer PRIVATE -fno-exceptions -UNDEBUG)
        target_compile_definitions(${name}_no_exceptions_fuzzer PRIVATE TOML_ENABLE_UNRELEASED_FEATURES=1)
        list(APPEND fuzzers ${name}_no_exceptions_fuzzer)
    endforeach()
endif()

foreach(fuzzer IN LISTS fuzzers)
    target_link_libraries(${fuzzer} PRIVATE tomlplusplus::tomlplusplus $ENV{LIB_FUZZING_ENGINE})
    target_compile_features(${fuzzer} PRIVATE cxx_std_17)
    if(DEFINED ENV{OUT})
        install(TARGETS ${fuzzer} DESTINATION $ENV{OUT})
        install(FILES toml.dict DESTINATION $ENV{OUT} RENAME ${fuzzer}.dict)
        install(FILES toml.options DESTINATION $ENV{OUT} RENAME ${fuzzer}.options)
    endif()
endforeach()

if(NOT DEFINED ENV{OUT})
    message(WARNING "Cannot install if $OUT is not defined!")
endif()
