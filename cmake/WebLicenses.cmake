file(GLOB_RECURSE DAWN_LICENSES "${CACHE_DIR}/ports/emdawnwebgpu/*LICENSE*")
if(NOT DAWN_LICENSES)
  message(FATAL_ERROR "Could not find the emdawnwebgpu license in ${CACHE_DIR}")
endif()
list(GET DAWN_LICENSES 0 DAWN_LICENSE)

set(TEXT "")
foreach(entry
    "SpacePeanut|${SOURCE_DIR}/LICENSE"
    "SDL|${SOURCE_DIR}/third_party/SDL/LICENSE.txt"
    "Dear ImGui|${SOURCE_DIR}/third_party/imgui/LICENSE.txt"
    "ducc0|${SOURCE_DIR}/third_party/ducc0/LICENSE"
    "GLM|${GLM_DIR}/copying.txt"
    "Emdawnwebgpu (Dawn)|${DAWN_LICENSE}"
    "Emscripten|${EMSCRIPTEN_DIR}/LICENSE"
    "musl|${EMSCRIPTEN_DIR}/system/lib/libc/musl/COPYRIGHT"
    "LLVM libc++|${EMSCRIPTEN_DIR}/system/lib/libcxx/LICENSE.TXT")
  string(REPLACE "|" ";" entry "${entry}")
  list(GET entry 0 name)
  list(GET entry 1 path)
  file(READ "${path}" license)
  string(APPEND TEXT "==== ${name} ====\n\n${license}\n\n")
endforeach()
file(WRITE "${OUTPUT}" "${TEXT}")
