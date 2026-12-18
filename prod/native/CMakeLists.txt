cmake_minimum_required(VERSION 3.26.0)

include(FetchContent)

# set path for our local includes
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/building/cmake")
list(APPEND CMAKE_PREFIX_PATH "${CMAKE_BINARY_DIR}/build/${CMAKE_BUILD_TYPE}/generators")

foreach(path ${CMAKE_PREFIX_PATH})
    message(STATUS "Prefix Path: ${path}")
endforeach()

foreach(path ${CMAKE_MODULE_PATH})
    message(STATUS "Module Path: ${path}")
endforeach()


include(otel_read_properties)
otel_read_properties("../../project.properties" "_PROJECT_PROPERTIES_")

# Keep only the numeric prefix for project(VERSION ...), e.g. 1.2.3 from 1.2.3~tech_preview.
string(REGEX MATCH "^[0-9]+(\\.[0-9]+)?(\\.[0-9]+)?(\\.[0-9]+)?" _PROJECT_PROPERTIES_VERSION_SHORT "${_PROJECT_PROPERTIES_VERSION}")

if(NOT _PROJECT_PROPERTIES_VERSION_SHORT)
    message(FATAL_ERROR "Invalid project version for CMake project(VERSION ...): ${_PROJECT_PROPERTIES_VERSION}")
endif()

if(NOT DEFINED ENV{BUILDING_CONAN_DEPENDENCIES_ONLY})
    if(DEFINED ENV{GITHUB_SHA})
        set(GITHUB_SHA $ENV{GITHUB_SHA})
        message(STATUS "GITHUB_SHA: ${GITHUB_SHA}")
    else()
        message(STATUS "GITHUB_SHA is not defined in the environment. Trying to get hash from source tree")
        include(otel_get_git_version)
        otel_git_get_hash(_COMMIT_HASH_REV)
        set(_PROJECT_PROPERTIES_VERSION "${_PROJECT_PROPERTIES_VERSION}~${_COMMIT_HASH_REV}")
    endif()
endif()

message(STATUS "Project version: ${_PROJECT_PROPERTIES_VERSION}")

project("opentelemetry-php-distro"
    VERSION ${_PROJECT_PROPERTIES_VERSION_SHORT}
    LANGUAGES C CXX
)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(RELEASE_BUILD false)
set(DEBUG_BUILD false)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(RELEASE_BUILD true)
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(DEBUG_BUILD true)
else()
    message(FATAL_ERROR "Build type not supported: ${CMAKE_BUILD_TYPE}")
endif()


if (SKIP_CONAN_INSTALL)
    message(STATUS "Skipping conan dependencies installation")
else()
    message(STATUS "${CMAKE_SOURCE_DIR}/building/install_dependencies.sh  --build_output_path ${CMAKE_BINARY_DIR} --build_preset ${CMAKE_PRESET_NAME} --build_type ${CMAKE_BUILD_TYPE}")
    execute_process(
        COMMAND ${CMAKE_SOURCE_DIR}/building/install_dependencies.sh  --build_output_path ${CMAKE_BINARY_DIR} --build_preset ${CMAKE_PRESET_NAME} --build_type ${CMAKE_BUILD_TYPE}
        COMMAND_ERROR_IS_FATAL ANY
    )
endif()

# Detect Alpine/MUSLC build
if(EXISTS /etc/alpine-release)
    set(MUSL_BUILD true)
endif()

if ((NOT ${CMAKE_SYSTEM_NAME} STREQUAL "Linux") OR (NOT ${CMAKE_SYSTEM_PROCESSOR} STREQUAL "x86_64" AND NOT ${CMAKE_SYSTEM_PROCESSOR} STREQUAL "aarch64"))
     message(FATAL_ERROR "System or architecture not supported")
endif()

include(otel_set_default_build_options)

message(STATUS "Detected ${CMAKE_CXX_COMPILER_ID} compiler version: ${CMAKE_CXX_COMPILER_VERSION}")

include(otel_conan_debugsymbols)

otel_array_to_list(${_PROJECT_PROPERTIES_SUPPORTED_PHP_VERSIONS} _supported_php_versions)

# Every supported PHP version is built twice: NTS (target suffix: none) and ZTS (suffix: _zts, headers configured with --enable-zts).
set(_supported_php_nts_versions ${_supported_php_versions})
foreach(_php_version ${_supported_php_nts_versions})
    list(APPEND _supported_php_versions ${_php_version}_zts)
endforeach()

message(STATUS "Supported PHP versions (NTS and ZTS) ${_supported_php_versions}")

FetchContent_Declare(
  OpenTelemetryProto
  GIT_REPOSITORY https://github.com/open-telemetry/opentelemetry-proto.git
  GIT_TAG        ${_PROJECT_PROPERTIES_OTEL_PROTO_VERSION}
)
FetchContent_MakeAvailable(OpenTelemetryProto)

set(_OPENTELEMETRY_PROTO_PATH "${CMAKE_BINARY_DIR}/_deps/opentelemetryproto-src")

message(STATUS "OpenTelemetry OTLP protobuf available at ${_OPENTELEMETRY_PROTO_PATH}")

FetchContent_Declare(
  OpenTelemetryOpAmp
  GIT_REPOSITORY https://github.com/open-telemetry/opamp-spec.git
  GIT_TAG        ${_PROJECT_PROPERTIES_OTEL_OPAMP_PROTO_VERSION}
)
FetchContent_MakeAvailable(OpenTelemetryOpAmp)

set(_OPENTELEMETRY_OPAMP_PROTO_PATH "${CMAKE_BINARY_DIR}/_deps/opentelemetryopamp-src")

message(STATUS "OpenTelemetry OpAmp protobuf available at ${_OPENTELEMETRY_PROTO_PATH}")



find_package(CURL 8.10.1 REQUIRED)
find_package(libunwind 1.8.1 REQUIRED)
find_package(Boost 1.86 REQUIRED CONFIG)
find_package(GTest 1.15.0 REQUIRED)
find_package(magic_enum 0.9.6 REQUIRED)
find_package(protobuf REQUIRED)
find_package(nlohmann_json REQUIRED)

foreach(_php_version ${_supported_php_versions})
    find_package(php-headers-${_php_version} ${_PROJECT_PROPERTIES_PHP_HEADERS_VERSION} REQUIRED)
endforeach()

if(DEFINED ENV{BUILDING_CONAN_DEPENDENCIES_ONLY})
    message(STATUS "Building only conan dependencies, exiting")
    return()
endif()

enable_testing()

add_subdirectory(libcommon)
add_subdirectory(libphpbridge)
add_subdirectory(libotlp)
add_subdirectory(libopamp)
add_subdirectory(libsemconv)
add_subdirectory(loader)
add_subdirectory(extension)
add_subdirectory(phpbridge_extension)
