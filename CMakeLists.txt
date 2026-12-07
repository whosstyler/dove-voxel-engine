cmake_minimum_required(VERSION 3.20)
project(VoxelEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

file(GLOB_RECURSE VOXEL_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/src/*.cpp
    ${CMAKE_SOURCE_DIR}/src/*.h)
file(GLOB_RECURSE VOXEL_SHADERS CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/shaders/*.hlsl
    ${CMAKE_SOURCE_DIR}/shaders/*.hlsli)

# Shaders are compiled at runtime (D3DCompileFromFile, F5 hot reload); keep VS from compiling them.
set_source_files_properties(${VOXEL_SHADERS} PROPERTIES VS_TOOL_OVERRIDE "None" HEADER_FILE_ONLY ON)

add_executable(VoxelEngine ${VOXEL_SOURCES} ${VOXEL_SHADERS})
target_include_directories(VoxelEngine PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(VoxelEngine PRIVATE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS
    "VOXEL_SHADER_DIR=\"${CMAKE_SOURCE_DIR}/shaders\"")
target_link_libraries(VoxelEngine PRIVATE d3d11 dxgi d3dcompiler dxguid windowscodecs ole32 user32 gdi32 xaudio2)

if(MSVC)
    target_compile_options(VoxelEngine PRIVATE /W3 /MP /utf-8 /permissive- /Zc:__cplusplus)
    set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT VoxelEngine)
    set_property(TARGET VoxelEngine PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

# Ship shaders next to the executable as a fallback (the source dir is searched first for live editing).
add_custom_command(TARGET VoxelEngine POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/shaders $<TARGET_FILE_DIR:VoxelEngine>/shaders)
