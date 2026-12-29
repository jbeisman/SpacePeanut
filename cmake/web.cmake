include(FetchContent)

set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS FALSE)

add_compile_options(-fwasm-exceptions -msimd128)
add_link_options(-fwasm-exceptions)

add_library(webgpu_dawn INTERFACE)
add_library(dawn::webgpu_dawn ALIAS webgpu_dawn)
target_compile_options(webgpu_dawn INTERFACE --use-port=emdawnwebgpu)
target_link_options(webgpu_dawn INTERFACE --use-port=emdawnwebgpu)

FetchContent_Declare(glm
  URL https://github.com/g-truc/glm/archive/1.0.3.tar.gz
  URL_HASH SHA512=0a490f0c79cd4a8ba54f37358f8917cef961dab9e61417c84ae0959c61bc860e5b83f4fb7f27169fb3d08eef1d84131bddde23d60876922310205c901b1273aa
  SYSTEM
)
FetchContent_MakeAvailable(glm)
