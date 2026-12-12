cmake_minimum_required(VERSION 3.5)
cmake_policy(SET CMP0048 NEW)
if(POLICY CMP0091)
  cmake_policy(SET CMP0091 NEW)
endif()
project (Bloaty VERSION 1.1)
include(CTest)
include(GNUInstallDirs)
set(CMAKE_CXX_STANDARD 20)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)  # Group projects in visual studio

# Options we define for users.
option(BLOATY_ENABLE_ASAN "Enable address sanitizer." OFF)
option(BLOATY_ENABLE_UBSAN "Enable undefined behavior sanitizer." OFF)
option(BLOATY_ENABLE_CMAKETARGETS "Enable installing cmake target files." ON)
option(BLOATY_ENABLE_BUILDID "Enable build id." ON)
option(BLOATY_ENABLE_RE2 "Enable the support for regular expression functions." ON)
option(BLOATY_PREFER_SYSTEM_ABSL "Prefer to use the system absl if available" YES)
option(BLOATY_PREFER_SYSTEM_CAPSTONE "Prefer to use the system capstone if available" YES)
option(BLOATY_PREFER_SYSTEM_PROTOBUF "Prefer to use the system protobuf if available" YES)
option(BLOATY_PREFER_SYSTEM_RE2 "Prefer to use the system re2 if available" YES)
option(BLOATY_PREFER_SYSTEM_ZLIB "Prefer to use the system zlib if available" YES)
option(BLOATY_PREFER_SYSTEM_ZSTD "Prefer to use the system zstd if available" YES)

if(UNIX OR MINGW)
find_package(PkgConfig)
if(BLOATY_PREFER_SYSTEM_ZLIB)
  find_package(ZLIB)
endif()
if(BLOATY_PREFER_SYSTEM_ZSTD)
  pkg_search_module(ZSTD libzstd)
endif()
if(BLOATY_ENABLE_RE2 AND BLOATY_PREFER_SYSTEM_RE2)
  pkg_search_module(RE2 re2)
endif()
if(BLOATY_PREFER_SYSTEM_CAPSTONE)
  pkg_search_module(CAPSTONE capstone)
endif()
if(BLOATY_PREFER_SYSTEM_PROTOBUF)
  pkg_search_module(PROTOBUF protobuf)
endif()
if(BLOATY_ENABLE_RE2)
  if(RE2_FOUND)
    MESSAGE(STATUS "System re2 found, using")
  else()
    MESSAGE(STATUS "System re2 not found, using bundled version")
  endif()
endif()
if(CAPSTONE_FOUND)
  MESSAGE(STATUS "System capstone found, using")
else()
  MESSAGE(STATUS "System capstone not found, using bundled version")
endif()
if(PROTOBUF_FOUND)
  MESSAGE(STATUS "System protobuf found, using")
else()
  MESSAGE(STATUS "System protobuf not found, using bundled version")
endif()
if (ZLIB_FOUND)
  MESSAGE(STATUS "System zlib found, using")
else()
  MESSAGE(STATUS "System zlib not found, using bundled version")
endif()
if (ZSTD_FOUND)
  MESSAGE(STATUS "System zstd found, using")
else()
  MESSAGE(STATUS "System zstd not found, using bundled version")
endif()
endif()

if(BLOATY_PREFER_SYSTEM_ABSL)
  find_package(absl CONFIG)
endif()
if(absl_FOUND)
  MESSAGE(STATUS "System absl found, using")
else()
  MESSAGE(STATUS "System absl not found, using bundled version")
endif()

# Set default build type.
if(NOT CMAKE_BUILD_TYPE)
  message(STATUS "Setting build type to 'RelWithDebInfo' as none was specified.")
  set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING
      "Choose the type of build, options are: Debug Release RelWithDebInfo MinSizeRel."
      FORCE)
endif()

# Helper function for checking out Git submodules.
function(init_submodule PATH)
  message(STATUS "initializing submodule ${PATH}")
  execute_process(
    COMMAND git submodule update --init --recursive "${PATH}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  )
endfunction()

# Add third_party libraries, disabling as much as we can of their builds.

if(NOT absl_FOUND)
  init_submodule(third_party/abseil-cpp)
  set(BLOATY_BUILD_TESTING_SAVE "${BUILD_TESTING}")
  set(BUILD_TESTING OFF)
  set(ABSL_MSVC_STATIC_RUNTIME ON)
  set(ABSL_ENABLE_INSTALL OFF)
  add_subdirectory(third_party/abseil-cpp EXCLUDE_FROM_ALL)
  set(BUILD_TESTING "${BLOATY_BUILD_TESTING_SAVE}")
endif()

if(BLOATY_ENABLE_RE2)
  add_definitions(-DUSE_RE2)
endif()

include(CheckCXXCompilerFlag)

# Set MSVC runtime before including thirdparty libraries
if(MSVC)
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.15)
    set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded$<$<CONFIG:Debug>:Debug>)
  else()
    # Link also the runtime library statically so that MSVCR*.DLL is not required at runtime.
    # https://msdn.microsoft.com/en-us/library/2kzt1wy3.aspx
    # This is achieved by replacing msvc option /MD with /MT and /MDd with /MTd
    # http://www.cmake.org/Wiki/CMake_FAQ#How_can_I_build_my_MSVC_application_with_a_static_runtime.3F
    foreach(flag_var
        CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELEASE
        CMAKE_CXX_FLAGS_MINSIZEREL CMAKE_CXX_FLAGS_RELWITHDEBINFO)
      if (flag_var MATCHES "/MD")
        string(REGEX REPLACE "/MD" "/MT" ${flag_var} "${${flag_var}}")
      endif()
    endforeach()
  endif()
endif()

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads REQUIRED)

if(UNIX OR MINGW)
  if(BLOATY_ENABLE_RE2)
    if(RE2_FOUND)
      include_directories(${RE2_INCLUDE_DIRS})
    else()
      init_submodule(third_party/re2)
      set(RE2_BUILD_TESTING OFF CACHE BOOL "enable testing for RE2" FORCE)
      set(RE2_INSTALL OFF CACHE BOOL "install RE2" FORCE)
      add_subdirectory(third_party/re2 EXCLUDE_FROM_ALL)
      include_directories(third_party/re2)
    endif()
  endif()
  if(CAPSTONE_FOUND)
    # Work around pkg-config files that incorrectly point to include/capstone
    # instead of include e.g. homebrew's capstone package
    get_filename_component(CAPSTONE_DIR_NAME "${CAPSTONE_INCLUDE_DIRS}" NAME)
    if(CAPSTONE_DIR_NAME STREQUAL "capstone")
      get_filename_component(CAPSTONE_INCLUDE_DIRS "${CAPSTONE_INCLUDE_DIRS}" DIRECTORY)
    endif()
    include_directories(${CAPSTONE_INCLUDE_DIRS})
  else()
    init_submodule(third_party/capstone)
    set(BUILD_STATIC_LIBS ON CACHE BOOL "Build static library" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared library" FORCE)
    set(CAPSTONE_BUILD_TESTS OFF CACHE BOOL "Build tests" FORCE)
    set(CAPSTONE_BUILD_CSTOOL OFF CACHE BOOL "Build cstool" FORCE)
    set(CAPSTONE_BUILD_CSTEST OFF CACHE BOOL "Build cstest" FORCE)
    set(CAPSTONE_INSTALL OFF CACHE BOOL "Install capstone" FORCE)
    set(CAPSTONE_ARCHITECTURE_DEFAULT OFF CACHE BOOL "Enable all Capstone architectures" FORCE)
    set(CAPSTONE_ARM_SUPPORT ON CACHE BOOL "ARM support" FORCE)
    set(CAPSTONE_ARM64_SUPPORT ON CACHE BOOL "ARM64 support" FORCE)
    set(CAPSTONE_MIPS_SUPPORT ON CACHE BOOL "MIPS support" FORCE)
    set(CAPSTONE_PPC_SUPPORT ON CACHE BOOL "PPC support" FORCE)
    set(CAPSTONE_SPARC_SUPPORT ON CACHE BOOL "SPARC support" FORCE)
    set(CAPSTONE_X86_SUPPORT ON CACHE BOOL "X86 support" FORCE)
    add_subdirectory(third_party/capstone EXCLUDE_FROM_ALL)
    include_directories(third_party/capstone/include)
  endif()
  if(PROTOBUF_FOUND)
    include_directories(${PROTOBUF_INCLUDE_DIRS})
  else()
    init_submodule(third_party/protobuf)
    set(protobuf_INSTALL OFF CACHE BOOL "Install protobuf binaries and file" FORCE)
    set(protobuf_BUILD_TESTS OFF CACHE BOOL "enable tests for proto2" FORCE)
    set(protobuf_BUILD_SHARED_LIBS OFF CACHE BOOL "enable shared libs for proto2" FORCE)
    set(protobuf_WITH_ZLIB OFF CACHE BOOL "Build protobuf with zlib support" FORCE)
    add_subdirectory(third_party/protobuf EXCLUDE_FROM_ALL)
    include_directories(SYSTEM third_party/protobuf/src)

    # Work around gcc warning in protobuf's message_lite.cc
    # See https://github.com/protocolbuffers/protobuf/issues/6419
    CHECK_CXX_COMPILER_FLAG("-Wno-stringop-overflow" COMPILER_SUPPORTS_WNO_STRINGOP_OVERFLOW)
    CHECK_CXX_COMPILER_FLAG("-Wno-stringop-overread" COMPILER_SUPPORTS_WNO_STRINGOP_OVERREAD)
    if(COMPILER_SUPPORTS_WNO_STRINGOP_OVERFLOW)
      target_compile_options(libprotobuf PRIVATE -Wno-stringop-overflow)
      target_compile_options(libprotobuf-lite PRIVATE -Wno-stringop-overflow)
      target_compile_options(libprotoc PRIVATE -Wno-stringop-overflow)
    endif()
    if(COMPILER_SUPPORTS_WNO_STRINGOP_OVERREAD)
      target_compile_options(libprotobuf PRIVATE -Wno-stringop-overread)
      target_compile_options(libprotobuf-lite PRIVATE -Wno-stringop-overread)
      target_compile_options(libprotoc PRIVATE -Wno-stringop-overread)
    endif()
  endif()
  if(NOT ZLIB_FOUND)
    init_submodule(third_party/zlib)
    include_directories(SYSTEM third_party/zlib)
    include_directories(${CMAKE_CURRENT_BINARY_DIR}/third_party/zlib)
    set(ZLIB_BUILD_TESTING OFF CACHE BOOL "Build zlib tests and examples" FORCE)
    set(ZLIB_BUILD_SHARED OFF CACHE BOOL "Build zlib shared library" FORCE)
    set(ZLIB_BUILD_STATIC ON CACHE BOOL "Build zlib static library" FORCE)
    set(ZLIB_INSTALL OFF CACHE BOOL "Install zlib" FORCE)
    add_subdirectory(third_party/zlib EXCLUDE_FROM_ALL)
  endif()
  if(ZSTD_FOUND)
    include_directories(${ZSTD_INCLUDE_DIRS})
  else()
    init_submodule(third_party/zstd)
    set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "build zstd programs" FORCE)
    set(ZSTD_BUILD_SHARED OFF CACHE BOOL "build zstd shared lib" FORCE)
    set(ZSTD_BUILD_STATIC ON CACHE BOOL "build zstd static lib" FORCE)
    set(ZSTD_BUILD_CONTRIB OFF CACHE BOOL "build zstd contrib programs" FORCE)
    set(ZSTD_BUILD_TESTS OFF CACHE BOOL "build zstd tests" FORCE)
    set(ZSTD_BUILD_COMPRESSION OFF CACHE BOOL "build zstd compression" FORCE)
    set(ZSTD_BUILD_DICTBUILDER OFF CACHE BOOL "build zstd dictbuilder" FORCE)
    set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "build zstd legacy support" FORCE)
    set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "build zstd multithread support" FORCE)
    include_directories(SYSTEM third_party/zstd/lib)
    add_subdirectory(third_party/zstd/build/cmake EXCLUDE_FROM_ALL)
  endif()
else()
  if(BLOATY_ENABLE_RE2)
    init_submodule(third_party/re2)
    set(RE2_BUILD_TESTING OFF CACHE BOOL "enable testing for RE2" FORCE)
    set(RE2_INSTALL OFF CACHE BOOL "install RE2" FORCE)
    add_subdirectory(third_party/re2 EXCLUDE_FROM_ALL)
    include_directories(third_party/re2)
    set_property(TARGET re2 PROPERTY FOLDER "third_party")
  endif()

  set(BUILD_STATIC_LIBS ON CACHE BOOL "Build static library" FORCE)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared library" FORCE)
  set(CAPSTONE_BUILD_TESTS OFF CACHE BOOL "Build tests" FORCE)
  set(CAPSTONE_BUILD_CSTOOL OFF CACHE BOOL "Build cstool" FORCE)
  set(CAPSTONE_BUILD_CSTEST OFF CACHE BOOL "Build cstest" FORCE)
  set(CAPSTONE_INSTALL OFF CACHE BOOL "Install capstone" FORCE)
  set(CAPSTONE_ARCHITECTURE_DEFAULT OFF CACHE BOOL "Enable all Capstone architectures" FORCE)
  set(CAPSTONE_ARM_SUPPORT ON CACHE BOOL "ARM support" FORCE)
  set(CAPSTONE_ARM64_SUPPORT ON CACHE BOOL "ARM64 support" FORCE)
  set(CAPSTONE_MIPS_SUPPORT ON CACHE BOOL "MIPS support" FORCE)
  set(CAPSTONE_PPC_SUPPORT ON CACHE BOOL "PPC support" FORCE)
  set(CAPSTONE_SPARC_SUPPORT ON CACHE BOOL "SPARC support" FORCE)
  set(CAPSTONE_X86_SUPPORT ON CACHE BOOL "X86 support" FORCE)
  init_submodule(third_party/capstone)
  add_subdirectory(third_party/capstone EXCLUDE_FROM_ALL)
  include_directories(third_party/capstone/include)
  set_property(TARGET capstone PROPERTY FOLDER "third_party")

  set(protobuf_INSTALL OFF CACHE BOOL "Install protobuf binaries and file" FORCE)
  set(protobuf_BUILD_TESTS OFF CACHE BOOL "enable tests for proto2" FORCE)
  set(protobuf_BUILD_SHARED_LIBS OFF CACHE BOOL "enable shared libs for proto2" FORCE)
  set(protobuf_WITH_ZLIB OFF CACHE BOOL "Build protobuf with zlib support" FORCE)
  init_submodule(third_party/protobuf)
  add_subdirectory(third_party/protobuf EXCLUDE_FROM_ALL)
  include_directories(SYSTEM third_party/protobuf/src)

  # Work around MSVC internal compiler error with C++17 in protobuf's descriptor_visitor.h
  # Set C++20 for protobuf targets only
  if(MSVC)
    set_property(TARGET libprotobuf PROPERTY CXX_STANDARD 20)
    set_property(TARGET libprotobuf-lite PROPERTY CXX_STANDARD 20)
    set_property(TARGET libprotoc PROPERTY CXX_STANDARD 20)
    set_property(TARGET protoc PROPERTY CXX_STANDARD 20)
  endif()

  # Work around gcc warning in protobuf's message_lite.cc
  # See https://github.com/protocolbuffers/protobuf/issues/6419
  CHECK_CXX_COMPILER_FLAG("-Wno-stringop-overflow" COMPILER_SUPPORTS_WNO_STRINGOP_OVERFLOW)
  CHECK_CXX_COMPILER_FLAG("-Wno-stringop-overread" COMPILER_SUPPORTS_WNO_STRINGOP_OVERREAD)
  if(COMPILER_SUPPORTS_WNO_STRINGOP_OVERFLOW)
    target_compile_options(libprotobuf PRIVATE -Wno-stringop-overflow)
    target_compile_options(libprotobuf-lite PRIVATE -Wno-stringop-overflow)
    target_compile_options(libprotoc PRIVATE -Wno-stringop-overflow)
  endif()
  if(COMPILER_SUPPORTS_WNO_STRINGOP_OVERREAD)
    target_compile_options(libprotobuf PRIVATE -Wno-stringop-overread)
    target_compile_options(libprotobuf-lite PRIVATE -Wno-stringop-overread)
    target_compile_options(libprotoc PRIVATE -Wno-stringop-overread)
  endif()

  init_submodule(third_party/zlib)
  include_directories(third_party/zlib)
  include_directories(${CMAKE_CURRENT_BINARY_DIR}/third_party/zlib)
  set(ZLIB_BUILD_TESTING OFF CACHE BOOL "Build zlib tests and examples" FORCE)
  set(ZLIB_BUILD_SHARED OFF CACHE BOOL "Build zlib shared library" FORCE)
  set(ZLIB_BUILD_STATIC ON CACHE BOOL "Build zlib static library" FORCE)
  set(ZLIB_INSTALL OFF CACHE BOOL "Install zlib" FORCE)
  add_subdirectory(third_party/zlib EXCLUDE_FROM_ALL)
  set_property(TARGET zlibstatic PROPERTY FOLDER "third_party")

  init_submodule(third_party/zstd)
  set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "build zstd programs" FORCE)
  set(ZSTD_BUILD_SHARED OFF CACHE BOOL "build zstd shared lib" FORCE)
  set(ZSTD_BUILD_STATIC ON CACHE BOOL "build zstd static lib" FORCE)
  set(ZSTD_BUILD_CONTRIB OFF CACHE BOOL "build zstd contrib programs" FORCE)
  set(ZSTD_BUILD_TESTS OFF CACHE BOOL "build zstd tests" FORCE)
  set(ZSTD_BUILD_COMPRESSION OFF CACHE BOOL "build zstd compression" FORCE)
  set(ZSTD_BUILD_DICTBUILDER OFF CACHE BOOL "build zstd dictbuilder" FORCE)
  set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "build zstd legacy support" FORCE)
  set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "build zstd multithread support" FORCE)
  set(ZSTD_USE_STATIC_RUNTIME ON CACHE BOOL "link zstd static runtime" FORCE)
  include_directories(third_party/zstd/lib)
  add_subdirectory(third_party/zstd/build/cmake EXCLUDE_FROM_ALL)
  set_property(TARGET libzstd_static PROPERTY FOLDER "third_party")

  set_property(TARGET libprotobuf PROPERTY FOLDER "third_party")
  set_property(TARGET libprotobuf-lite PROPERTY FOLDER "third_party")
  set_property(TARGET libprotoc PROPERTY FOLDER "third_party")
  set_property(TARGET protoc PROPERTY FOLDER "third_party")
endif()

include_directories(.)
include_directories(src)
if(NOT absl_FOUND)
  init_submodule(third_party/abseil-cpp)
  include_directories(third_party/abseil-cpp)
endif()
include_directories("${CMAKE_CURRENT_BINARY_DIR}/src")

include_directories(SYSTEM third_party/demangle/config)
include_directories(SYSTEM third_party/demangle/llvm/include)
include_directories(SYSTEM third_party/demangle/swift/include)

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

set_source_files_properties(
  ${DEMANGLE_SOURCES}
  PROPERTIES COMPILE_DEFINITIONS NDEBUG)

# Baseline build flags.
if(MSVC)
  set(CMAKE_CXX_FLAGS "/EHsc /wd4018 /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX")
  set_source_files_properties(${DEMANGLE_SOURCES}
                              PROPERTIES COMPILE_FLAGS "/wd4244 /wd4267")
else()
  set(CMAKE_CXX_FLAGS "-W -Wall -Wno-sign-compare")
  set(CMAKE_CXX_FLAGS_DEBUG "-g")
  set(CMAKE_CXX_FLAGS_RELEASE "-O2")
  set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "-O2 -g1")
  set_source_files_properties(${DEMANGLE_SOURCES}
                              PROPERTIES COMPILE_FLAGS -Wno-unused-parameter)
endif()

add_definitions(
  -DLLVM_DISABLE_ABI_BREAKING_CHECKS_ENFORCING=1
  -DSWIFT_STDLIB_HAS_TYPE_PRINTING=1
  -DSWIFT_SUPPORT_OLD_MANGLING=1
)

if(APPLE)
elseif(UNIX)
  if(BLOATY_ENABLE_BUILDID)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--build-id")
  endif()
endif()

# When using Ninja, compiler output won't be colorized without this.
CHECK_CXX_COMPILER_FLAG(-fdiagnostics-color=always SUPPORTS_COLOR_ALWAYS)
if(SUPPORTS_COLOR_ALWAYS)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fdiagnostics-color=always")
endif()

# Implement ASAN/UBSAN options
if(BLOATY_ENABLE_ASAN)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=address")
  set(CMAKE_LINKER_FLAGS_DEBUG "${CMAKE_LINKER_FLAGS_DEBUG} -fsanitize=address")
endif()

if(BLOATY_ENABLE_UBSAN)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=undefined")
  set(CMAKE_LINKER_FLAGS_DEBUG "${CMAKE_LINKER_FLAGS_DEBUG} -fsanitize=undefined")
endif()

if(DEFINED ENV{CXXFLAGS})
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} $ENV{CXXFLAGS}")
endif()

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/src)
if(PROTOBUF_FOUND)
  add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.cc
           ${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.h
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/bloaty.proto
    COMMAND protoc ${CMAKE_CURRENT_SOURCE_DIR}/src/bloaty.proto
        --cpp_out=${CMAKE_CURRENT_BINARY_DIR}/src
        -I${CMAKE_CURRENT_SOURCE_DIR}/src
  )
else()
  add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.cc
           ${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.h
    DEPENDS protoc ${CMAKE_CURRENT_SOURCE_DIR}/src/bloaty.proto
    COMMAND protoc ${CMAKE_CURRENT_SOURCE_DIR}/src/bloaty.proto
        --cpp_out=${CMAKE_CURRENT_BINARY_DIR}/src
        -I${CMAKE_CURRENT_SOURCE_DIR}/src
  )
endif()

file(COPY ${CMAKE_CURRENT_SOURCE_DIR}/src/bloaty_package.bloaty
     DESTINATION ${CMAKE_CURRENT_BINARY_DIR})

add_library(libbloaty STATIC
    src/bloaty.cc
    src/bloaty.h
    src/disassemble.cc
    ${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.cc
    ${CMAKE_CURRENT_BINARY_DIR}/src/bloaty.pb.h
    src/dwarf/attr.h
    src/dwarf/attr.cc
    src/dwarf/dwarf_util.cc
    src/dwarf/debug_info.cc
    src/dwarf/line_info.cc
    src/dwarf.cc
    src/dwarf_constants.h
    src/eh_frame.cc
    src/elf.cc
    src/macho.cc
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

    ${DEMANGLE_SOURCES}
    )
set_property(TARGET libbloaty PROPERTY FOLDER "bloaty")

set(LIBBLOATY_LIBS libbloaty)
set(LIBBLOATY_DEPS "")

if(UNIX OR MINGW)
  if(PROTOBUF_FOUND)
    list(APPEND LIBBLOATY_DEPS ${PROTOBUF_LIBRARIES})
  else()
    list(APPEND LIBBLOATY_DEPS libprotobuf)
  endif()
  if(BLOATY_ENABLE_RE2)
    if(RE2_FOUND)
      list(APPEND LIBBLOATY_DEPS ${RE2_LIBRARIES})
    else()
      list(APPEND LIBBLOATY_DEPS re2)
    endif()
  endif()
  if(CAPSTONE_FOUND)
    list(APPEND LIBBLOATY_DEPS ${CAPSTONE_LIBRARIES})
  else()
    list(APPEND LIBBLOATY_DEPS capstone)
  endif()
  if(ZLIB_FOUND)
    list(APPEND LIBBLOATY_DEPS ZLIB::ZLIB)
  else()
    list(APPEND LIBBLOATY_DEPS zlibstatic)
  endif()
  if(ZSTD_FOUND)
    list(APPEND LIBBLOATY_DEPS ${ZSTD_LIBRARIES})
  else()
    list(APPEND LIBBLOATY_DEPS libzstd_static)
  endif()
else()
  set(LIBBLOATY_DEPS libprotobuf capstone)
  if(BLOATY_ENABLE_RE2)
    list(APPEND LIBBLOATY_DEPS  re2)
  endif()
  list(APPEND LIBBLOATY_DEPS zlibstatic)
  list(APPEND LIBBLOATY_DEPS libzstd_static)
endif()

if(UNIX OR MINGW)
  if(BLOATY_ENABLE_RE2)
    if(RE2_FOUND)
      link_directories(${RE2_LIBRARY_DIRS})
    endif()
  endif()
  if(CAPSTONE_FOUND)
    link_directories(${CAPSTONE_LIBRARY_DIRS})
  endif()
  if(PROTOBUF_FOUND)
    link_directories(${PROTOBUF_LIBRARY_DIRS})
  endif()
  if(ZSTD_FOUND)
    link_directories(${ZSTD_LIBRARY_DIRS})
  endif()
endif()

list(APPEND LIBBLOATY_DEPS
  absl::config
  absl::core_headers
  absl::demangle_internal
  absl::int128
  absl::optional
  absl::str_format
  absl::strings
  # Referenced by ABSL_DCHECK inlined from generated bloaty.pb.h when
  # building against system protobuf via pkg-config without -DNDEBUG.
  absl::log_internal_message
  absl::log_internal_check_op
  Threads::Threads
)

target_link_libraries(libbloaty ${LIBBLOATY_DEPS})

if(DEFINED ENV{LIB_FUZZING_ENGINE})
  message("LIB_FUZZING_ENGINE set, building fuzz_target instead of Bloaty")
  add_executable(fuzz_target tests/fuzz_target.cc)
  target_link_libraries(fuzz_target ${LIBBLOATY_LIBS} $ENV{LIB_FUZZING_ENGINE})
else()
  add_executable(bloaty src/main.cc)
  target_link_libraries(bloaty ${LIBBLOATY_LIBS})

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

  if (IS_DIRECTORY "${PROJECT_SOURCE_DIR}/tests")
    enable_testing()

    find_package(Python COMPONENTS Interpreter)
    find_program(LIT_EXECUTABLE NAMES lit-script.py lit.py lit)
    find_program(FILECHECK_EXECUTABLE FileCheck)
    find_program(YAML2OBJ_EXECUTABLE yaml2obj)
    if(Python_FOUND AND LIT_EXECUTABLE AND FILECHECK_EXECUTABLE AND YAML2OBJ_EXECUTABLE)
      set(BLOATY_SRC_DIR ${PROJECT_SOURCE_DIR})
      set(BLOATY_OBJ_DIR ${PROJECT_BINARY_DIR})
      configure_file(tests/lit.site.cfg.in tests/lit.site.cfg @ONLY)

      add_custom_target(check-bloaty
        COMMAND ${Python_EXECUTABLE} ${LIT_EXECUTABLE} -sv ${PROJECT_BINARY_DIR}/tests --param bloaty=$<TARGET_FILE:bloaty>
        DEPENDS
          bloaty
          ${CMAKE_CURRENT_SOURCE_DIR}/tests/lit.cfg
          ${CMAKE_CURRENT_BINARY_DIR}/tests/lit.site.cfg
        COMMENT "Running bloaty tests..."
        USES_TERMINAL)
      set_property(TARGET check-bloaty PROPERTY FOLDER "tests")
    endif()

    if(BUILD_TESTING)
      option(INSTALL_GTEST "" OFF)
      set(BUILD_GMOCK OFF CACHE BOOL "Build googlemock" FORCE)
      init_submodule(third_party/googletest)
      add_subdirectory(third_party/googletest EXCLUDE_FROM_ALL)
      include_directories(third_party/googletest/googletest/include)

      set(TEST_TARGETS
          bloaty_test
          bloaty_test_pe
          bloaty_misc_test
          range_map_test
          )

      foreach(target ${TEST_TARGETS})
        add_executable(${target} tests/${target}.cc)
        target_link_libraries(${target} ${LIBBLOATY_LIBS} gtest_main)
        set_property(TARGET ${target} PROPERTY FOLDER "tests")
      endforeach(target)

      add_executable(fuzz_test tests/fuzz_target.cc tests/fuzz_driver.cc)
      target_link_libraries(fuzz_test ${LIBBLOATY_LIBS})
      set_property(TARGET fuzz_test PROPERTY FOLDER "tests")

      foreach(testlib gtest gtest_main)
        set_property(TARGET ${testlib} PROPERTY FOLDER "tests/libs")
      endforeach(testlib)

      file(GLOB fuzz_corpus tests/testdata/fuzz_corpus/*)

      add_test(NAME range_map_test COMMAND range_map_test)
      add_test(NAME bloaty_test_x86-64 COMMAND bloaty_test WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/linux-x86_64)
      add_test(NAME bloaty_test_x86 COMMAND bloaty_test WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/linux-x86)
      add_test(NAME bloaty_test_pe_x64 COMMAND bloaty_test_pe WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/PE/x64)
      add_test(NAME bloaty_test_pe_x86 COMMAND bloaty_test_pe WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/PE/x86)
      add_test(NAME bloaty_misc_test COMMAND bloaty_misc_test WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/misc)
      add_test(NAME fuzz_test COMMAND fuzz_test ${fuzz_corpus} WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests/testdata/fuzz_corpus)
    endif()
  endif()

  if(BLOATY_ENABLE_CMAKETARGETS)
    install(EXPORT ${PROJECT_NAME}Targets
      NAMESPACE ${PROJECT_NAME}::
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME}")
  endif()
endif()
