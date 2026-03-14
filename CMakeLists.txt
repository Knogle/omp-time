cmake_minimum_required(VERSION 3.20)
project(omp_time LANGUAGES CXX)

# Build example:
#   cmake -S . -B build \
#     -DOPENMP_SDK_PATH=/path/to/open.mp/SDK \
#     -DAMX_INCLUDE_PATH=/path/to/open.mp/lib/pawn/source
#   cmake --build build --config Release
#
# 32-bit build (for 32-bit open.mp servers):
#   cmake -S . -B build32 \
#     -DOPENMP_SDK_PATH=/path/to/open.mp/SDK \
#     -DAMX_INCLUDE_PATH=/path/to/open.mp/lib/pawn/source \
#     -DFORCE_32_BIT=ON
#   cmake --build build32 --config Release

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(FORCE_32_BIT "Force 32-bit build on UNIX (-m32)." OFF)
if (UNIX AND FORCE_32_BIT)
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m32")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m32")
  set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -m32")
  set_property(GLOBAL PROPERTY FIND_LIBRARY_USE_LIB64_PATHS OFF)
endif()

if (NOT DEFINED OPENMP_SDK_PATH)
  message(FATAL_ERROR "Set -DOPENMP_SDK_PATH to open.mp SDK root or include directory")
endif()

set(OMP_SDK_ROOT "${OPENMP_SDK_PATH}")
set(OMP_SDK_INCLUDE_DIR "")

if (EXISTS "${OPENMP_SDK_PATH}/include/sdk.hpp")
  set(OMP_SDK_ROOT "${OPENMP_SDK_PATH}")
  set(OMP_SDK_INCLUDE_DIR "${OPENMP_SDK_PATH}/include")
elseif (EXISTS "${OPENMP_SDK_PATH}/sdk.hpp")
  set(OMP_SDK_INCLUDE_DIR "${OPENMP_SDK_PATH}")
  get_filename_component(OMP_SDK_ROOT "${OPENMP_SDK_PATH}" DIRECTORY)
else()
  message(FATAL_ERROR "Could not find sdk.hpp under OPENMP_SDK_PATH=${OPENMP_SDK_PATH}")
endif()

add_library(omp-time SHARED
  src/main.cpp
)

# Core SDK include
set(_OMP_TIME_INCLUDES
  "${OMP_SDK_INCLUDE_DIR}"
)

# open.mp-sdk companion includes (header-only deps)
if (EXISTS "${OMP_SDK_ROOT}/lib/string-view-lite/include")
  list(APPEND _OMP_TIME_INCLUDES "${OMP_SDK_ROOT}/lib/string-view-lite/include")
endif()
if (EXISTS "${OMP_SDK_ROOT}/lib/span-lite/include")
  list(APPEND _OMP_TIME_INCLUDES "${OMP_SDK_ROOT}/lib/span-lite/include")
endif()
if (EXISTS "${OMP_SDK_ROOT}/lib/robin-hood-hashing/src/include")
  list(APPEND _OMP_TIME_INCLUDES "${OMP_SDK_ROOT}/lib/robin-hood-hashing/src/include")
endif()
if (EXISTS "${OMP_SDK_ROOT}/lib/glm")
  list(APPEND _OMP_TIME_INCLUDES "${OMP_SDK_ROOT}/lib/glm")
endif()

# amx/amx.h is usually outside open.mp-sdk itself.
set(AMX_INCLUDE_PATH "" CACHE PATH "Path containing amx/amx.h (e.g. open.mp/lib/pawn/source)")
if (NOT EXISTS "${OMP_SDK_INCLUDE_DIR}/amx/amx.h")
  if (AMX_INCLUDE_PATH STREQUAL "")
    # Try common relative locations from open.mp monorepo.
    if (EXISTS "${OMP_SDK_ROOT}/../lib/pawn/source/amx/amx.h")
      set(AMX_INCLUDE_PATH "${OMP_SDK_ROOT}/../lib/pawn/source")
    elseif (EXISTS "${OMP_SDK_ROOT}/../../lib/pawn/source/amx/amx.h")
      set(AMX_INCLUDE_PATH "${OMP_SDK_ROOT}/../../lib/pawn/source")
    endif()
  endif()

  if (AMX_INCLUDE_PATH STREQUAL "" OR NOT EXISTS "${AMX_INCLUDE_PATH}/amx/amx.h")
    message(FATAL_ERROR "Could not find amx/amx.h. Set -DAMX_INCLUDE_PATH=/path/to/open.mp/lib/pawn/source")
  endif()

  list(APPEND _OMP_TIME_INCLUDES "${AMX_INCLUDE_PATH}")

  # Pawn SDK often stores platform headers under subfolders like linux/sclinux.h.
  if (EXISTS "${AMX_INCLUDE_PATH}/linux")
    list(APPEND _OMP_TIME_INCLUDES "${AMX_INCLUDE_PATH}/linux")
  endif()
  if (EXISTS "${AMX_INCLUDE_PATH}/linux-elf")
    list(APPEND _OMP_TIME_INCLUDES "${AMX_INCLUDE_PATH}/linux-elf")
  endif()
  if (EXISTS "${AMX_INCLUDE_PATH}/linux-elf-clang")
    list(APPEND _OMP_TIME_INCLUDES "${AMX_INCLUDE_PATH}/linux-elf-clang")
  endif()
  if (EXISTS "${AMX_INCLUDE_PATH}/win32")
    list(APPEND _OMP_TIME_INCLUDES "${AMX_INCLUDE_PATH}/win32")
  endif()
endif()

target_include_directories(omp-time PRIVATE ${_OMP_TIME_INCLUDES})

target_compile_definitions(omp-time PRIVATE
  GLM_FORCE_QUAT_DATA_WXYZ
  NOMINMAX
  nssv_CONFIG_SELECT_STRING_VIEW=nssv_STRING_VIEW_NONSTD
  span_CONFIG_SELECT_SPAN=span_SPAN_NONSTD
)

if (CMAKE_SYSTEM_PROCESSOR MATCHES "(x86)|(X86)|(amd64)|(AMD64)")
  target_compile_definitions(omp-time PRIVATE GLM_FORCE_SSE2)
  if (UNIX)
    target_compile_options(omp-time PRIVATE -msse2 -mfpmath=sse)
  endif()
else()
  target_compile_definitions(omp-time PRIVATE GLM_FORCE_NEON)
endif()

if (WIN32)
  target_link_libraries(omp-time PRIVATE ws2_32)
endif()

# Keep component filename as omp-time(.so/.dll), not libomp-time.so
set_target_properties(omp-time PROPERTIES PREFIX "")
