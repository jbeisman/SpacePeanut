file(READ "${CMAKE_CURRENT_LIST_DIR}/../vcpkg.json" SP_VCPKG_MANIFEST)
string(JSON SP_VCPKG_COMMIT GET "${SP_VCPKG_MANIFEST}" builtin-baseline)

if(DEFINED ENV{VCPKG_ROOT})
  set(SP_VCPKG_ROOT "$ENV{VCPKG_ROOT}")
else()
  set(SP_VCPKG_ROOT "$ENV{HOME}/.cache/spacepeanut/vcpkg")
endif()

get_property(SP_IN_TRY_COMPILE GLOBAL PROPERTY IN_TRY_COMPILE)

if(NOT SP_IN_TRY_COMPILE)
  cmake_host_system_information(RESULT SP_ARCH QUERY OS_PLATFORM)
  if(SP_ARCH MATCHES "arm64|aarch64")
    set(SP_ARCH arm64)
  else()
    set(SP_ARCH x64)
  endif()

  if(CMAKE_HOST_APPLE)
    find_program(SP_BREW brew PATHS /opt/homebrew/bin /usr/local/bin REQUIRED)
    foreach(formula libomp pkgconf)
      execute_process(COMMAND "${SP_BREW}" list --versions ${formula}
                      RESULT_VARIABLE SP_MISSING OUTPUT_QUIET ERROR_QUIET)
      if(SP_MISSING)
        execute_process(COMMAND "${SP_BREW}" install ${formula} COMMAND_ERROR_IS_FATAL ANY)
      endif()
    endforeach()
    execute_process(COMMAND "${SP_BREW}" --prefix libomp
                    OUTPUT_VARIABLE OpenMP_ROOT OUTPUT_STRIP_TRAILING_WHITESPACE
                    COMMAND_ERROR_IS_FATAL ANY)

    set(SP_TRIPLET ${SP_ARCH}-osx-native)
    set(SP_SYSTEM Darwin)
    if(SP_ARCH STREQUAL "arm64")
      set(SP_OSX_ARCH arm64)
    else()
      set(SP_OSX_ARCH x86_64)
    endif()
    string(CONCAT SP_EXTRA
      "set(VCPKG_OSX_ARCHITECTURES ${SP_OSX_ARCH})\n"
      "if(PORT STREQUAL \"fftw3\")\n"
      "  string(APPEND VCPKG_C_FLAGS \" -I${OpenMP_ROOT}/include\")\n"
      "  set(VCPKG_LINKER_FLAGS \"-L${OpenMP_ROOT}/lib\")\n"
      "  set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DCMAKE_POLICY_DEFAULT_CMP0074=NEW \"-DOpenMP_ROOT=${OpenMP_ROOT}\")\n"
      "endif()\n")
  else()
    set(SP_TRIPLET ${SP_ARCH}-linux-native)
    set(SP_SYSTEM Linux)
    set(SP_EXTRA "")
  endif()

  if(SP_WEBGPU)
    list(APPEND VCPKG_MANIFEST_FEATURES webgpu)
    string(APPEND SP_EXTRA
      "if(PORT STREQUAL \"dawn\")\n"
      "  set(VCPKG_BUILD_TYPE release)\n"
      "endif()\n")
  endif()

  find_program(SP_GIT git REQUIRED)

  if(NOT EXISTS "${SP_VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
    execute_process(COMMAND "${SP_GIT}" clone https://github.com/microsoft/vcpkg.git "${SP_VCPKG_ROOT}"
                    COMMAND_ERROR_IS_FATAL ANY)
  endif()

  execute_process(COMMAND "${SP_GIT}" -C "${SP_VCPKG_ROOT}" rev-parse HEAD
                  OUTPUT_VARIABLE SP_VCPKG_HEAD OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT DEFINED ENV{VCPKG_ROOT} AND NOT SP_VCPKG_HEAD STREQUAL SP_VCPKG_COMMIT)
    execute_process(COMMAND "${SP_GIT}" -C "${SP_VCPKG_ROOT}" fetch origin COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${SP_GIT}" -C "${SP_VCPKG_ROOT}" checkout --detach "${SP_VCPKG_COMMIT}"
                    COMMAND_ERROR_IS_FATAL ANY)
    file(REMOVE "${SP_VCPKG_ROOT}/vcpkg")
  endif()

  set(SP_OVERLAY "${CMAKE_BINARY_DIR}/vcpkg-overlay")

  file(REMOVE_RECURSE "${SP_OVERLAY}/ports/fftw3")
  file(MAKE_DIRECTORY "${SP_OVERLAY}")
  execute_process(COMMAND "${SP_GIT}" -C "${SP_VCPKG_ROOT}" archive "${SP_VCPKG_COMMIT}" ports/fftw3
                  COMMAND tar -x -C "${SP_OVERLAY}"
                  COMMAND_ERROR_IS_FATAL ANY)
  file(READ "${SP_OVERLAY}/ports/fftw3/vcpkg.json" SP_FFTW_MANIFEST)
  string(REPLACE "(linux | android) & arm" "(linux | android | osx) & arm"
         SP_FFTW_PATCHED "${SP_FFTW_MANIFEST}")
  if(CMAKE_HOST_APPLE AND SP_ARCH STREQUAL "arm64" AND SP_FFTW_PATCHED STREQUAL SP_FFTW_MANIFEST)
    message(FATAL_ERROR "Could not enable NEON in the vcpkg fftw3 port")
  endif()
  file(WRITE "${SP_OVERLAY}/ports/fftw3/vcpkg.json" "${SP_FFTW_PATCHED}")

  file(WRITE "${SP_OVERLAY}/triplets/${SP_TRIPLET}.cmake"
    "set(VCPKG_TARGET_ARCHITECTURE ${SP_ARCH})\n"
    "set(VCPKG_CRT_LINKAGE dynamic)\n"
    "set(VCPKG_LIBRARY_LINKAGE dynamic)\n"
    "set(VCPKG_CMAKE_SYSTEM_NAME ${SP_SYSTEM})\n"
    "set(VCPKG_C_FLAGS \"-march=native\")\n"
    "set(VCPKG_CXX_FLAGS \"-march=native\")\n"
    "${SP_EXTRA}")

  set(VCPKG_OVERLAY_PORTS "${SP_OVERLAY}/ports" CACHE STRING "")
  set(VCPKG_OVERLAY_TRIPLETS "${SP_OVERLAY}/triplets" CACHE STRING "")
  set(VCPKG_TARGET_TRIPLET ${SP_TRIPLET} CACHE STRING "")
  set(VCPKG_HOST_TRIPLET ${SP_TRIPLET} CACHE STRING "")
endif()

include("${SP_VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")

if(NOT SP_IN_TRY_COMPILE AND CMAKE_GENERATOR MATCHES "Ninja" AND NOT CMAKE_MAKE_PROGRAM)
  execute_process(COMMAND "${SP_VCPKG_ROOT}/vcpkg" fetch ninja --x-stderr-status
                  OUTPUT_VARIABLE SP_NINJA OUTPUT_STRIP_TRAILING_WHITESPACE
                  COMMAND_ERROR_IS_FATAL ANY)
  set(CMAKE_MAKE_PROGRAM "${SP_NINJA}" CACHE FILEPATH "" FORCE)
endif()
