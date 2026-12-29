cmake_minimum_required(VERSION 3.22)
if(POLICY CMP0141)
  cmake_policy(SET CMP0141 NEW)
endif()
if(POLICY CMP0147)
  cmake_policy(SET CMP0147 NEW)
endif()
project(Bloaty VERSION 1.1)
include(GNUInstallDirs)
option(BUILD_TESTING "Build the testing tree." ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_OPTIMIZE_DEPENDENCIES ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)  # Group projects in visual studio

# Options we define for users.
option(BLOATY_ENABLE_ASAN "Enable address sanitizer." OFF)
option(BLOATY_ENABLE_UBSAN "Enable undefined behavior sanitizer." OFF)
option(BLOATY_ENABLE_CMAKETARGETS "Enable installing cmake target files." ON)
option(BLOATY_ENABLE_BUILDID "Enable build id." ON)
option(BLOATY_ENABLE_RE2 "Enable the support for regular expression functions." ON)
set(BLOATY_EXTRA_CXX_FLAGS "" CACHE STRING
    "Extra C++ compile flags applied only to Bloaty targets.")
set(BLOATY_PROTOC_EXECUTABLE "" CACHE FILEPATH
    "Optional path to a prebuilt protoc matching the protobuf version.")
set(_bloaty_fuzz_default "")
if(DEFINED ENV{LIB_FUZZING_ENGINE})
  set(_bloaty_fuzz_default "$ENV{LIB_FUZZING_ENGINE}")
endif()
set(BLOATY_LIB_FUZZING_ENGINE "${_bloaty_fuzz_default}" CACHE STRING
    "Fuzzing engine link flags or library path (seeded from LIB_FUZZING_ENGINE).")
unset(_bloaty_fuzz_default)
set(_bloaty_assertions_default OFF)
if(BLOATY_LIB_FUZZING_ENGINE)
  set(_bloaty_assertions_default ON)
endif()
option(BLOATY_ENABLE_ASSERTIONS
       "Keep assert() enabled in non-Debug builds (defaults ON for fuzz builds)."
       ${_bloaty_assertions_default})
unset(_bloaty_assertions_default)
option(BLOATY_PREFER_SYSTEM_ABSL "Prefer to use the system absl if available" YES)
option(BLOATY_PREFER_SYSTEM_CAPSTONE "Prefer to use the system capstone if available" YES)
option(BLOATY_PREFER_SYSTEM_PROTOBUF "Prefer to use the system protobuf if available" YES)
option(BLOATY_PREFER_SYSTEM_RE2 "Prefer to use the system re2 if available" YES)
option(BLOATY_PREFER_SYSTEM_ZLIB "Prefer to use the system zlib if available" YES)
option(BLOATY_PREFER_SYSTEM_ZSTD "Prefer to use the system zstd if available" YES)

if(BLOATY_PREFER_SYSTEM_ZLIB)
  find_package(ZLIB)
endif()
if(BLOATY_PREFER_SYSTEM_ABSL)
  find_package(absl CONFIG)
endif()
if(UNIX OR MINGW)
  find_package(PkgConfig)
  if(PkgConfig_FOUND)
    if(BLOATY_PREFER_SYSTEM_ZSTD)
      pkg_search_module(ZSTD IMPORTED_TARGET libzstd)
    endif()
    if(BLOATY_ENABLE_RE2 AND BLOATY_PREFER_SYSTEM_RE2)
      pkg_search_module(RE2 IMPORTED_TARGET re2)
    endif()
    if(BLOATY_PREFER_SYSTEM_CAPSTONE)
      pkg_search_module(CAPSTONE IMPORTED_TARGET capstone)
    endif()
    if(NOT BLOATY_LIB_FUZZING_ENGINE AND BLOATY_PREFER_SYSTEM_PROTOBUF)
      pkg_search_module(PROTOBUF IMPORTED_TARGET protobuf)
    endif()
  endif()
endif()

if(BLOATY_ENABLE_RE2)
  if(RE2_FOUND)
    message(STATUS "System re2 found, using")
  else()
    message(STATUS "System re2 not found, using bundled version")
  endif()
endif()
if(CAPSTONE_FOUND)
  message(STATUS "System capstone found, using")
else()
  message(STATUS "System capstone not found, using bundled version")
endif()
if(BLOATY_LIB_FUZZING_ENGINE)
  message(STATUS "Fuzzing build enabled, skipping protobuf")
elseif(PROTOBUF_FOUND)
  message(STATUS "System protobuf found, using")
else()
  message(STATUS "System protobuf not found, using bundled version")
endif()
if(ZLIB_FOUND)
  message(STATUS "System zlib found, using")
else()
  message(STATUS "System zlib not found, using bundled version")
endif()
if(ZSTD_FOUND)
  message(STATUS "System zstd found, using")
else()
  message(STATUS "System zstd not found, using bundled version")
endif()
if(absl_FOUND)
  message(STATUS "System absl found, using")
else()
  message(STATUS "System absl not found, using bundled version")
endif()

# Set default build type for single-config generators.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  message(STATUS "Setting build type to 'RelWithDebInfo' as none was specified.")
  set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING
      "Choose the type of build, options are: Debug Release RelWithDebInfo MinSizeRel."
      FORCE)
endif()

# Set MSVC runtime and intra-project parallelism before adding third-party libraries.
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  if(CMAKE_GENERATOR MATCHES "Visual Studio")
    add_compile_options(/MP)
  endif()
endif()

# Helper function for checking out missing Git submodules once.
function(init_submodule PATH)
  if(ARGC GREATER 1)
    set(_sentinel "${ARGV1}")
  else()
    set(_sentinel "CMakeLists.txt")
  endif()
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${PATH}/${_sentinel}")
    return()
  endif()
  if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
    message(FATAL_ERROR
      "Missing bundled dependency ${PATH} (expected ${_sentinel}) and "
      "${CMAKE_CURRENT_SOURCE_DIR} is not a Git checkout.")
  endif()
  message(STATUS "Initializing submodule ${PATH}")
  execute_process(
    COMMAND git submodule update --init --recursive "${PATH}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    RESULT_VARIABLE _submodule_result
  )
  if(NOT _submodule_result EQUAL 0)
    message(FATAL_ERROR
      "git submodule update failed for ${PATH} (exit ${_submodule_result})")
  endif()
endfunction()

# Add third_party libraries, disabling as much as we can of their builds.

if(NOT absl_FOUND)
  init_submodule(third_party/abseil-cpp)
  set(BUILD_TESTING OFF)
  set(ABSL_BUILD_TESTING OFF)
  set(ABSL_MSVC_STATIC_RUNTIME ON)
  set(ABSL_ENABLE_INSTALL OFF)
  add_subdirectory(third_party/abseil-cpp EXCLUDE_FROM_ALL)
  unset(BUILD_TESTING)
endif()

include(CheckCXXCompilerFlag)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads REQUIRED)

if(BLOATY_ENABLE_RE2)
  if(RE2_FOUND)
    set(BLOATY_RE2_TARGET PkgConfig::RE2)
  else()
    init_submodule(third_party/re2)
    set(RE2_BUILD_TESTING OFF CACHE BOOL "enable testing for RE2" FORCE)
    set(RE2_INSTALL OFF CACHE BOOL "install RE2" FORCE)
    add_subdirectory(third_party/re2 EXCLUDE_FROM_ALL)
    set_property(TARGET re2 PROPERTY FOLDER "third_party")
    set(BLOATY_RE2_TARGET re2)
  endif()
endif()

if(CAPSTONE_FOUND)
  # Work around pkg-config files that point to include/capstone instead of
  # include (e.g. Homebrew's capstone package).
  set(_capstone_inc "")
  foreach(_dir IN LISTS CAPSTONE_INCLUDE_DIRS)
    get_filename_component(_dir_name "${_dir}" NAME)
    if(_dir_name STREQUAL "capstone")
      get_filename_component(_dir "${_dir}" DIRECTORY)
    endif()
    list(APPEND _capstone_inc "${_dir}")
  endforeach()
  set_target_properties(PkgConfig::CAPSTONE PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${_capstone_inc}")
  set(BLOATY_CAPSTONE_TARGET PkgConfig::CAPSTONE)
else()
  init_submodule(third_party/capstone)
  set(BUILD_STATIC_LIBS ON CACHE BOOL "Build static library" FORCE)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared library" FORCE)
  set(CAPSTONE_BUILD_TESTS OFF CACHE BOOL "Build tests" FORCE)
  set(CAPSTONE_BUILD_CSTOOL OFF CACHE BOOL "Build cstool" FORCE)
  set(CAPSTONE_BUILD_CSTEST OFF CACHE BOOL "Build cstest" FORCE)
  set(CAPSTONE_BUILD_MACOS_THIN ON CACHE BOOL "Disable universal2 builds on macOS" FORCE)
  set(CAPSTONE_INSTALL OFF CACHE BOOL "Install capstone" FORCE)
  set(CAPSTONE_ARCHITECTURE_DEFAULT OFF CACHE BOOL "Enable all Capstone architectures" FORCE)
  set(CAPSTONE_ARM_SUPPORT ON CACHE BOOL "ARM support" FORCE)
  set(CAPSTONE_ARM64_SUPPORT ON CACHE BOOL "ARM64 support" FORCE)
  set(CAPSTONE_MIPS_SUPPORT ON CACHE BOOL "MIPS support" FORCE)
  set(CAPSTONE_PPC_SUPPORT ON CACHE BOOL "PPC support" FORCE)
  set(CAPSTONE_SPARC_SUPPORT ON CACHE BOOL "SPARC support" FORCE)
  set(CAPSTONE_X86_SUPPORT ON CACHE BOOL "X86 support" FORCE)
  set(CAPSTONE_X86_ATT_DISABLE ON CACHE BOOL "Disable x86 AT&T syntax" FORCE)
  add_subdirectory(third_party/capstone EXCLUDE_FROM_ALL)
  # Link capstone_static (STATIC) instead of capstone (OBJECT): under
  # CMAKE_OPTIMIZE_DEPENDENCIES, CMake drops target_link_libraries() edges from
  # STATIC to OBJECT targets (CMake #24058), racing parallel MSBuild/Make builds.
  set_property(TARGET capstone capstone_static PROPERTY FOLDER "third_party")
  set(BLOATY_CAPSTONE_TARGET capstone_static)
endif()

if(ZLIB_FOUND)
  set(BLOATY_ZLIB_TARGET ZLIB::ZLIB)
else()
  init_submodule(third_party/zlib)
  set(ZLIB_BUILD_TESTING OFF CACHE BOOL "Build zlib tests and examples" FORCE)
  set(ZLIB_BUILD_SHARED OFF CACHE BOOL "Build zlib shared library" FORCE)
  set(ZLIB_BUILD_STATIC ON CACHE BOOL "Build zlib static library" FORCE)
  set(ZLIB_INSTALL OFF CACHE BOOL "Install zlib" FORCE)
  add_subdirectory(third_party/zlib EXCLUDE_FROM_ALL)
  set_property(TARGET zlibstatic PROPERTY FOLDER "third_party")
  set(BLOATY_ZLIB_TARGET zlibstatic)
endif()

if(BLOATY_LIB_FUZZING_ENGINE)
  # Fuzz target only links libbloaty and does not use protobuf or protoc.
elseif(PROTOBUF_FOUND)
  set(BLOATY_PROTOBUF_TARGET PkgConfig::PROTOBUF)
  if(BLOATY_PROTOC_EXECUTABLE)
    if(NOT EXISTS "${BLOATY_PROTOC_EXECUTABLE}")
      message(FATAL_ERROR "BLOATY_PROTOC_EXECUTABLE does not exist: ${BLOATY_PROTOC_EXECUTABLE}")
    endif()
    set(_bloaty_protoc_cmd "${BLOATY_PROTOC_EXECUTABLE}")
    set(_bloaty_protoc_dep "${BLOATY_PROTOC_EXECUTABLE}")
  else()
    find_program(PROTOC_EXECUTABLE NAMES protoc REQUIRED)
    set(_bloaty_protoc_cmd "${PROTOC_EXECUTABLE}")
    set(_bloaty_protoc_dep "${PROTOC_EXECUTABLE}")
  endif()
else()
  init_submodule(third_party/protobuf)
  set(protobuf_INSTALL OFF CACHE BOOL "Install protobuf binaries and file" FORCE)
  set(protobuf_BUILD_TESTS OFF CACHE BOOL "enable tests for proto2" FORCE)
  set(protobuf_BUILD_SHARED_LIBS OFF CACHE BOOL "enable shared libs for proto2" FORCE)
  set(protobuf_WITH_ZLIB OFF CACHE BOOL "Build protobuf with zlib support" FORCE)
  if(BLOATY_PROTOC_EXECUTABLE)
    if(NOT EXISTS "${BLOATY_PROTOC_EXECUTABLE}")
      message(FATAL_ERROR "BLOATY_PROTOC_EXECUTABLE does not exist: ${BLOATY_PROTOC_EXECUTABLE}")
    endif()
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/third_party/protobuf/version.json" _pb_version_json)
    if(NOT _pb_version_json MATCHES "\"protoc_version\"[ \t]*:[ \t]*\"([0-9]+\\.[0-9]+(\\.[0-9]+)?)\"")
      message(FATAL_ERROR "Could not parse protoc_version from third_party/protobuf/version.json")
    endif()
    set(_expected_protoc_ver "${CMAKE_MATCH_1}")
    execute_process(
      COMMAND "${BLOATY_PROTOC_EXECUTABLE}" --version
      OUTPUT_VARIABLE _protoc_ver_out
      RESULT_VARIABLE _protoc_ver_rc
      OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT _protoc_ver_rc EQUAL 0 OR NOT _protoc_ver_out MATCHES "libprotoc ([0-9]+\\.[0-9]+(\\.[0-9]+)?)")
      message(FATAL_ERROR
        "Failed to query version from BLOATY_PROTOC_EXECUTABLE (${BLOATY_PROTOC_EXECUTABLE}): ${_protoc_ver_out}")
    endif()
    set(_actual_protoc_ver "${CMAKE_MATCH_1}")
    if(NOT _actual_protoc_ver STREQUAL _expected_protoc_ver)
      message(FATAL_ERROR
        "BLOATY_PROTOC_EXECUTABLE version ${_actual_protoc_ver} does not match "
        "bundled protobuf ${_expected_protoc_ver}")
    endif()
    message(STATUS "Using host protoc ${_actual_protoc_ver}: ${BLOATY_PROTOC_EXECUTABLE}")
    set(protobuf_BUILD_PROTOC_BINARIES OFF CACHE BOOL "Build protoc compiler" FORCE)
    set(protobuf_BUILD_LIBPROTOC OFF CACHE BOOL "Build libprotoc" FORCE)
    set(protobuf_BUILD_LIBUPB OFF CACHE BOOL "Build libupb" FORCE)
    set(_bloaty_protoc_cmd "${BLOATY_PROTOC_EXECUTABLE}")
    set(_bloaty_protoc_dep "${BLOATY_PROTOC_EXECUTABLE}")
  else()
    set(protobuf_BUILD_PROTOC_BINARIES ON CACHE BOOL "Build protoc compiler" FORCE)
    set(protobuf_BUILD_LIBUPB ON CACHE BOOL "Build libupb" FORCE)
    set(_bloaty_protoc_cmd "$<TARGET_FILE:protoc>")
    set(_bloaty_protoc_dep protoc)
  endif()
  add_subdirectory(third_party/protobuf EXCLUDE_FROM_ALL)
  foreach(_pb_target libprotobuf libprotobuf-lite libprotoc protoc)
    if(TARGET ${_pb_target})
      set_property(TARGET ${_pb_target} PROPERTY FOLDER "third_party")
    endif()
  endforeach()
  set(BLOATY_PROTOBUF_TARGET libprotobuf)

  if(NOT MSVC)
    # Work around GCC warning in protobuf's message_lite.cc.
    # Test the positive -W flag because GCC silently ignores unknown -Wno-* flags.
    # See https://github.com/protocolbuffers/protobuf/issues/6419
    check_cxx_compiler_flag("-Wstringop-overflow" COMPILER_SUPPORTS_WSTRINGOP_OVERFLOW)
    check_cxx_compiler_flag("-Wstringop-overread" COMPILER_SUPPORTS_WSTRINGOP_OVERREAD)
    foreach(_pb_target libprotobuf libprotobuf-lite libprotoc)
      if(TARGET ${_pb_target})
        if(COMPILER_SUPPORTS_WSTRINGOP_OVERFLOW)
          target_compile_options(${_pb_target} PRIVATE -Wno-stringop-overflow)
        endif()
        if(COMPILER_SUPPORTS_WSTRINGOP_OVERREAD)
          target_compile_options(${_pb_target} PRIVATE -Wno-stringop-overread)
        endif()
      endif()
    endforeach()
  endif()
endif()

if(ZSTD_FOUND)
  set(BLOATY_ZSTD_TARGET PkgConfig::ZSTD)
else()
  init_submodule(third_party/zstd build/cmake/CMakeLists.txt)
  set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "build zstd programs" FORCE)
  set(ZSTD_BUILD_SHARED OFF CACHE BOOL "build zstd shared lib" FORCE)
  set(ZSTD_BUILD_STATIC ON CACHE BOOL "build zstd static lib" FORCE)
  set(ZSTD_BUILD_CONTRIB OFF CACHE BOOL "build zstd contrib programs" FORCE)
  set(ZSTD_BUILD_TESTS OFF CACHE BOOL "build zstd tests" FORCE)
  set(ZSTD_BUILD_COMPRESSION OFF CACHE BOOL "build zstd compression" FORCE)
  set(ZSTD_BUILD_DICTBUILDER OFF CACHE BOOL "build zstd dictbuilder" FORCE)
  set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "build zstd legacy support" FORCE)
  set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "build zstd multithread support" FORCE)
  if(MSVC)
    set(ZSTD_USE_STATIC_RUNTIME ON CACHE BOOL "link zstd static runtime" FORCE)
  endif()
  add_subdirectory(third_party/zstd/build/cmake EXCLUDE_FROM_ALL)
  set_property(TARGET libzstd_static PROPERTY FOLDER "third_party")
  set(BLOATY_ZSTD_TARGET libzstd_static)
endif()

set(LLVM_DEMANGLE_SOURCES
    third_party/demangle/llvm/lib/Demangle/ItaniumDemangle.cpp
    third_party/demangle/llvm/lib/Demangle/MicrosoftDemangle.cpp
    third_party/demangle/llvm/lib/Demangle/MicrosoftDemangleNodes.cpp
    third_party/demangle/llvm/lib/Demangle/RustDemangle.cpp
)

set(SWIFT_DEMANGLE_SOURCES
    third_party/demangle/swift/lib/Demangling/Context.cpp
    third_party/demangle/swift/lib/Demangling/Demangler.cpp
    third_party/demangle/swift/lib/Demangling/DemanglingErrorHandling.cpp
    third_party/demangle/swift/lib/Demangling/ManglingUtils.cpp
    third_party/demangle/swift/lib/Demangling/NodeDumper.cpp
    third_party/demangle/swift/lib/Demangling/NodePrinter.cpp
    third_party/demangle/swift/lib/Demangling/OldDemangler.cpp
    third_party/demangle/swift/lib/Demangling/Ownership.cpp
    third_party/demangle/swift/lib/Demangling/Punycode.cpp
    third_party/demangle/swift/lib/Demangling/Remangler.cpp
)

set(DEMANGLE_SOURCES
    ${LLVM_DEMANGLE_SOURCES}
    ${SWIFT_DEMANGLE_SOURCES}
)

# Baseline build flags applied only to Bloaty's own targets so user-supplied
# CMAKE_CXX_FLAGS* and third-party build flags are preserved.
if(NOT MSVC)
  check_cxx_compiler_flag(-fdiagnostics-color=always SUPPORTS_COLOR_ALWAYS)
endif()
separate_arguments(_bloaty_extra_cxx_flags NATIVE_COMMAND "${BLOATY_EXTRA_CXX_FLAGS}")

function(bloaty_apply_flags target)
  cmake_parse_arguments(ARG "SKIP_ASSERTIONS" "" "" ${ARGN})
  if(MSVC)
    target_compile_options(${target} PRIVATE /EHsc /wd4018)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
  else()
    target_compile_options(${target} PRIVATE -W -Wall -Wno-sign-compare)
    if(SUPPORTS_COLOR_ALWAYS)
      target_compile_options(${target} PRIVATE -fdiagnostics-color=always)
    endif()
  endif()
  if(BLOATY_ENABLE_ASSERTIONS AND NOT ARG_SKIP_ASSERTIONS)
    if(MSVC)
      target_compile_options(${target} PRIVATE "$<$<NOT:$<CONFIG:Debug>>:/UNDEBUG>")
    else()
      target_compile_options(${target} PRIVATE "$<$<NOT:$<CONFIG:Debug>>:-UNDEBUG>")
    endif()
  endif()
  if(BLOATY_ENABLE_ASAN)
    target_compile_options(${target} PRIVATE -fsanitize=address)
    target_link_options(${target} PRIVATE -fsanitize=address)
  endif()
  if(BLOATY_ENABLE_UBSAN)
    target_compile_options(${target} PRIVATE -fsanitize=undefined)
    target_link_options(${target} PRIVATE -fsanitize=undefined)
  endif()
  if(_bloaty_extra_cxx_flags)
    target_compile_options(${target} PRIVATE ${_bloaty_extra_cxx_flags})
  endif()
  if(UNIX AND NOT APPLE AND BLOATY_ENABLE_BUILDID)
    get_target_property(_target_type ${target} TYPE)
    if(_target_type STREQUAL "EXECUTABLE")
      target_link_options(${target} PRIVATE -Wl,--build-id)
    endif()
  endif()
endfunction()

add_library(bloaty_demangle STATIC ${DEMANGLE_SOURCES})
target_include_directories(bloaty_demangle SYSTEM PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/demangle/config"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/demangle/llvm/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/demangle/swift/include"
)
target_compile_definitions(bloaty_demangle
  PUBLIC
    LLVM_DISABLE_ABI_BREAKING_CHECKS_ENFORCING=1
    SWIFT_STDLIB_HAS_TYPE_PRINTING=1
    SWIFT_SUPPORT_OLD_MANGLING=1
  PRIVATE
    NDEBUG
)
bloaty_apply_flags(bloaty_demangle SKIP_ASSERTIONS)
if(MSVC)
  target_compile_options(bloaty_demangle PRIVATE /wd4244 /wd4267)
else()
  target_compile_options(bloaty_demangle PRIVATE -Wno-unused-parameter)
endif()
set_property(TARGET bloaty_demangle PROPERTY FOLDER "third_party")

if(NOT BLOATY_LIB_FUZZING_ENGINE)
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/src")
  add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.cc"
           "${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.h"
    MAIN_DEPENDENCY "${CMAKE_CURRENT_SOURCE_DIR}/src/bloaty.proto"
    DEPENDS "${_bloaty_protoc_dep}"
    COMMAND "${_bloaty_protoc_cmd}"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/bloaty.proto"
            "--cpp_out=${CMAKE_CURRENT_BINARY_DIR}/src"
            "-I${CMAKE_CURRENT_SOURCE_DIR}/src"
    VERBATIM
  )

  add_library(bloaty_proto STATIC EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.cc"
    "${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.h"
  )
  target_include_directories(bloaty_proto PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/src")
  target_link_libraries(bloaty_proto PUBLIC
    ${BLOATY_PROTOBUF_TARGET}
    # Referenced by ABSL_DCHECK inlined from generated bloaty.pb.h when
    # building against system protobuf via pkg-config without -DNDEBUG.
    absl::log_internal_message
    absl::log_internal_check_op
  )
  if(NOT PROTOBUF_FOUND AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.25)
    set_target_properties(libprotobuf PROPERTIES SYSTEM ON)
  endif()
  bloaty_apply_flags(bloaty_proto)
  set_property(TARGET bloaty_proto PROPERTY FOLDER "bloaty")
endif()

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/src/bloaty_package.bloaty"
  "${CMAKE_CURRENT_BINARY_DIR}/bloaty_package.bloaty"
  COPYONLY
)

add_library(libbloaty STATIC
    src/bloaty.cc
    src/bloaty.h
    src/disassemble.cc
    src/disassemble.h
    src/dwarf/attr.h
    src/dwarf/attr.cc
    src/dwarf/dwarf_util.h
    src/dwarf/dwarf_util.cc
    src/dwarf/debug_info.h
    src/dwarf/debug_info.cc
    src/dwarf/line_info.h
    src/dwarf/line_info.cc
    src/dwarf.cc
    src/dwarf_constants.h
    src/eh_frame.cc
    src/elf.cc
    src/macho.cc
    src/options.h
    src/pe.cc
    third_party/lief_pe/pe_structures.h
    src/range_map.cc
    src/range_map.h
    src/re.h
    src/source_map.cc
    src/source_map.h
    src/util.cc
    src/util.h
    src/webassembly.cc
)
set_property(TARGET libbloaty PROPERTY FOLDER "bloaty")
target_include_directories(libbloaty PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
if(BLOATY_ENABLE_RE2)
  target_compile_definitions(libbloaty PUBLIC USE_RE2)
endif()
target_link_libraries(libbloaty
  PUBLIC
    ${BLOATY_CAPSTONE_TARGET}
  PRIVATE
    bloaty_demangle
    ${BLOATY_ZLIB_TARGET}
    ${BLOATY_ZSTD_TARGET}
    absl::demangle_internal
    Threads::Threads
)
if(BLOATY_ENABLE_RE2)
  target_link_libraries(libbloaty PUBLIC ${BLOATY_RE2_TARGET})
endif()
bloaty_apply_flags(libbloaty)

if(BLOATY_LIB_FUZZING_ENGINE)
  message(STATUS "BLOATY_LIB_FUZZING_ENGINE set, building fuzz_target instead of bloaty")
  add_executable(fuzz_target tests/fuzz_target.cc)
  target_link_libraries(fuzz_target PRIVATE libbloaty ${BLOATY_LIB_FUZZING_ENGINE})
  bloaty_apply_flags(fuzz_target)
else()
  add_library(bloaty_cli STATIC EXCLUDE_FROM_ALL
    src/cli.h
    src/cli.cc
    src/config_proto.h
    src/config_proto.cc
  )
  target_link_libraries(bloaty_cli
    PUBLIC
      libbloaty
    PRIVATE
      bloaty_proto
  )
  bloaty_apply_flags(bloaty_cli)
  set_property(TARGET bloaty_cli PROPERTY FOLDER "bloaty")

  add_executable(bloaty src/main.cc)
  target_link_libraries(bloaty PRIVATE bloaty_cli)
  bloaty_apply_flags(bloaty)

  set_property(TARGET bloaty PROPERTY FOLDER "bloaty")

  if(BLOATY_ENABLE_CMAKETARGETS)
    install(
      TARGETS bloaty
      EXPORT ${PROJECT_NAME}Targets
      RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )
  else()
    install(
      TARGETS bloaty
      RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )
  endif()

  if(BUILD_TESTING AND IS_DIRECTORY "${PROJECT_SOURCE_DIR}/tests")
    enable_testing()

    find_package(Python COMPONENTS Interpreter)
    find_program(LIT_EXECUTABLE NAMES lit-script.py lit.py lit)
    find_program(FILECHECK_EXECUTABLE FileCheck)
    find_program(YAML2OBJ_EXECUTABLE yaml2obj)
    if(Python_FOUND AND LIT_EXECUTABLE AND FILECHECK_EXECUTABLE AND YAML2OBJ_EXECUTABLE)
      set(BLOATY_SRC_DIR "${PROJECT_SOURCE_DIR}")
      set(BLOATY_OBJ_DIR "${PROJECT_BINARY_DIR}")
      configure_file(tests/lit.site.cfg.in tests/lit.site.cfg @ONLY)

      add_custom_target(check-bloaty
        COMMAND "${Python_EXECUTABLE}" "${LIT_EXECUTABLE}" -sv
                "${PROJECT_BINARY_DIR}/tests"
                "--param" "bloaty=$<TARGET_FILE:bloaty>"
        DEPENDS
          bloaty
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/lit.cfg"
          "${CMAKE_CURRENT_BINARY_DIR}/tests/lit.site.cfg"
        COMMENT "Running bloaty tests..."
        VERBATIM)
      set_property(TARGET check-bloaty PROPERTY FOLDER "tests")
    endif()

    set(INSTALL_GTEST OFF)
    set(BUILD_GMOCK OFF CACHE BOOL "Build googlemock" FORCE)
    init_submodule(third_party/googletest)
    add_subdirectory(third_party/googletest EXCLUDE_FROM_ALL)

    set(TEST_TARGETS
        bloaty_test
        bloaty_test_pe
        bloaty_misc_test
    )

    foreach(target ${TEST_TARGETS})
      add_executable(${target} tests/${target}.cc)
      target_link_libraries(${target} PRIVATE bloaty_cli gtest_main)
      bloaty_apply_flags(${target})
      set_property(TARGET ${target} PROPERTY FOLDER "tests")
    endforeach()

    add_executable(range_map_test tests/range_map_test.cc src/range_map.cc)
    target_include_directories(range_map_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(range_map_test PRIVATE gtest_main)
    bloaty_apply_flags(range_map_test)
    set_property(TARGET range_map_test PROPERTY FOLDER "tests")

    add_executable(fuzz_test tests/fuzz_target.cc tests/fuzz_driver.cc)
    target_link_libraries(fuzz_test PRIVATE libbloaty)
    bloaty_apply_flags(fuzz_test)
    set_property(TARGET fuzz_test PROPERTY FOLDER "tests")

    foreach(testlib gtest gtest_main)
      set_property(TARGET ${testlib} PROPERTY FOLDER "tests/libs")
    endforeach()

    # Build all test executables before running them.
    add_test(NAME build_test_executables
             COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --config $<CONFIG>
                     --target ${TEST_TARGETS} fuzz_test)
    set_tests_properties(build_test_executables PROPERTIES FIXTURES_SETUP test_executables)

    add_test(NAME range_map_test COMMAND range_map_test)
    add_test(NAME bloaty_test_x86-64 COMMAND bloaty_test
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/linux-x86_64")
    add_test(NAME bloaty_test_x86 COMMAND bloaty_test
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/linux-x86")
    add_test(NAME bloaty_test_pe_x64 COMMAND bloaty_test_pe
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/PE/x64")
    add_test(NAME bloaty_test_pe_x86 COMMAND bloaty_test_pe
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/PE/x86")
    add_test(NAME bloaty_misc_test COMMAND bloaty_misc_test
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/misc")
    add_test(NAME fuzz_test COMMAND fuzz_test
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/fuzz_corpus")
    set_tests_properties(range_map_test
                         bloaty_test_x86-64 bloaty_test_x86
                         bloaty_test_pe_x64 bloaty_test_pe_x86
                         bloaty_misc_test
                         fuzz_test
                         PROPERTIES FIXTURES_REQUIRED test_executables)
  endif()

  if(BLOATY_ENABLE_CMAKETARGETS)
    install(EXPORT ${PROJECT_NAME}Targets
      NAMESPACE ${PROJECT_NAME}::
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME}")
  endif()
endif()
