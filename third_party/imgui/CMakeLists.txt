cmake_minimum_required(VERSION 3.23 FATAL_ERROR)



# List of source files
set(IMGUI_CC_FILES
	imgui.cpp
	imgui_draw.cpp
	imgui_impl_opengl3.cpp
	imgui_impl_sdl3.cpp
	imgui_tables.cpp
	imgui_widgets.cpp
)

# List of public header files
set(IMGUI_PUBLIC_HH_FILES
	imgui.h
	imgui_impl_opengl3.h
	imgui_impl_sdl3.h
)


add_library(imgui SHARED)
target_sources(imgui PRIVATE ${IMGUI_CC_FILES})
target_sources(imgui PUBLIC FILE_SET HEADERS FILES ${IMGUI_PUBLIC_HH_FILES})

target_link_libraries(imgui PUBLIC OpenGL::GL SDL3::SDL3)

if(SP_WEBGPU)
	target_sources(imgui PRIVATE imgui_impl_wgpu.cpp)
	target_sources(imgui PUBLIC FILE_SET HEADERS FILES imgui_impl_wgpu.h)
	target_compile_definitions(imgui PUBLIC IMGUI_IMPL_WEBGPU_BACKEND_DAWN)
	target_link_libraries(imgui PUBLIC dawn::webgpu_dawn)

	if(APPLE)
		set_source_files_properties(imgui_impl_wgpu.cpp PROPERTIES COMPILE_OPTIONS "-x;objective-c++")
		target_link_libraries(imgui PRIVATE "-framework Cocoa" "-framework QuartzCore")
	endif()
endif()
