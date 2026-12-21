set(deps "${CMAKE_BINARY_DIR}/vkdeps")
file(MAKE_DIRECTORY "${deps}")
function(vk_dependency archive url sha)
    set(file "${deps}/${archive}")
    file(DOWNLOAD "${url}" "${file}" EXPECTED_HASH "SHA256=${sha}" TLS_VERIFY ON)
    if(NOT EXISTS "${file}.ready")
        file(ARCHIVE_EXTRACT INPUT "${file}" DESTINATION "${deps}")
        file(TOUCH "${file}.ready")
    endif()
endfunction()
set(tag vulkan-sdk-1.3.290.0)
vk_dependency(headers.zip "https://codeload.github.com/KhronosGroup/Vulkan-Headers/zip/refs/tags/${tag}"
    f6f4d9832a827d21f1e05364b82aebfb80bf59a75605c7d6a8c540c55bb82af9)
vk_dependency(volk.zip "https://codeload.github.com/zeux/volk/zip/refs/tags/${tag}"
    f09ac120613ad095709500e18954853783b82f598a54901696e5260dbeb121e1)
vk_dependency(glslang.tgz "https://registry.npmjs.org/@webgpu/glslang/-/glslang-0.0.15.tgz"
    7b193e085256435213b281d4782154ebbdf2c1ef1c8cb1d38cf75d8be82d97f8)

find_program(NODE node REQUIRED)
set(shader "${CMAKE_BINARY_DIR}/shaders.h")
add_custom_command(OUTPUT "${shader}"
    COMMAND "${NODE}" "${CMAKE_CURRENT_LIST_DIR}/compile.cjs" "${deps}/package" "${shader}"
    DEPENDS vulkan/compile.cjs vulkan/quad.vert vulkan/quad.frag VERBATIM)
target_compile_definitions(AN2Display PUBLIC AN2_VULKAN)
target_include_directories(AN2Display SYSTEM PRIVATE "${deps}/Vulkan-Headers-${tag}/include"
    "${deps}/volk-${tag}" "${CMAKE_BINARY_DIR}")
target_sources(AN2Display PRIVATE vulkan/vulkan.cpp "${shader}")
