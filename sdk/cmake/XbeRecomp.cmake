# Original Xbox static recompilation: xbe_recomp, the host runtime and add_xbe_image()
include_guard(GLOBAL)

get_filename_component(XBE_SDK_DIR ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)
# build scripts find the SDK's xdk folder and THIRD_PARTY.txt through this
file(TO_NATIVE_PATH "${XBE_SDK_DIR}" XBE_SDK_DIR_NATIVE)
file(WRITE ${CMAKE_BINARY_DIR}/sdk_dir.txt "${XBE_SDK_DIR_NATIVE}\n")

include(FetchContent)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zydis GIT_REPOSITORY https://github.com/zyantific/zydis.git GIT_TAG v4.1.1 GIT_SHALLOW TRUE)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.0 GIT_SHALLOW TRUE)
# SDL3 for controllers, static so it links into the exe
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
# guest threads read the pads, which SDL's debug-only main thread checks reject
set(SDL_ASSERTIONS release CACHE STRING "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.16 GIT_SHALLOW TRUE)
# Linux: the window, the keyboard and the sound go through SDL too
if(NOT WIN32)
    set(SDL_VIDEO ON CACHE BOOL "" FORCE)
    set(SDL_AUDIO ON CACHE BOOL "" FORCE)
    set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
    set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
endif()
# the Vulkan renderer loads vulkan-1.dll (libvulkan.so.1) at run time: the headers alone
FetchContent_Declare(vulkan_headers GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git GIT_TAG v1.4.304
    GIT_SHALLOW TRUE)
# DXC as Microsoft releases it: SPIR-V for Vulkan, which the Windows SDK's build leaves out
if(WIN32)
    FetchContent_Declare(dxc
        URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2505.1/dxc_2025_07_14.zip
        URL_HASH SHA256=9ad895a6b039e3a8f8c22a1009f866800b840a74b50db9218d13319e215ea8a4
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(zydis tomlplusplus imgui SDL3 vulkan_headers dxc)
else()
    # the same release built for Linux, libdxcompiler.so with its headers; DXGI_FORMAT comes from Microsoft's
    # DirectX-Headers, which the renderers' shared code names its formats by
    FetchContent_Declare(dxc
        URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2505.1/linux_dxc_2025_07_14.x86_64.tar.gz
        URL_HASH SHA256=f2213da1fc99dc8778c8823078e16ba97c7f80f86a1d4520ab1adf4b462bc48c
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_Declare(directx_headers GIT_REPOSITORY https://github.com/microsoft/DirectX-Headers.git GIT_TAG v1.614.1
        GIT_SHALLOW TRUE SOURCE_SUBDIR none)
    FetchContent_MakeAvailable(zydis tomlplusplus imgui SDL3 vulkan_headers dxc directx_headers)
endif()
# the shader compiler the Vulkan renderer runs, dxcompiler.dll and dxil.dll (libdxcompiler.so and libdxil.so): the
# release's unless XBE_DXC_DIR says
if(NOT XBE_DXC_DIR)
    if(WIN32)
        set(XBE_DXC_DIR ${dxc_SOURCE_DIR}/bin/x64)
    else()
        set(XBE_DXC_DIR ${dxc_SOURCE_DIR}/lib)
    endif()
endif()

# What the game needs to build its code on the player's PC (runtime/app/game_code.cpp), beside the executables: the
# recompiler, clang and lld from the toolchain building this, the game's configs, the XDK layouts they include and the
# headers the generated code includes
set(XBE_COMPILER_DIR ${CMAKE_BINARY_DIR}/compiler)
get_filename_component(XBE_LLVM_BIN ${CMAKE_CXX_COMPILER} DIRECTORY)
file(GLOB XBE_GAME_CONFIGS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/config/*.toml)
set(XBE_COMPILER_HEADERS ${XBE_SDK_DIR}/runtime/cpu/x86_ops.h ${XBE_SDK_DIR}/runtime/cpu/x86_context.h)
file(GLOB XBE_FREESTANDING_HEADERS CONFIGURE_DEPENDS ${XBE_SDK_DIR}/runtime/cpu/freestanding/*)
file(GLOB XBE_LAYOUTS CONFIGURE_DEPENDS ${XBE_SDK_DIR}/xdk/*/layout.toml)
set(XBE_COPY_LAYOUTS)
foreach(layout ${XBE_LAYOUTS})
    get_filename_component(build_dir ${layout} DIRECTORY)
    get_filename_component(build ${build_dir} NAME)
    list(APPEND XBE_COPY_LAYOUTS COMMAND ${CMAKE_COMMAND} -E make_directory ${XBE_COMPILER_DIR}/xdk/${build}
         COMMAND ${CMAKE_COMMAND} -E copy_if_different ${layout} ${XBE_COMPILER_DIR}/xdk/${build})
endforeach()
# Windows carries clang and lld along; on Linux the player's own clang++ builds the code
if(WIN32)
    set(XBE_COPY_TOOLCHAIN COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_LLVM_BIN}/clang.exe
        ${XBE_LLVM_BIN}/lld-link.exe ${XBE_SDK_DIR}/tools/LLVM-LICENSE.txt ${XBE_COMPILER_DIR})
else()
    set(XBE_COPY_TOOLCHAIN)
endif()
add_custom_target(compiler_files ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${XBE_COMPILER_DIR}/config ${XBE_COMPILER_DIR}/include/cpu
            ${XBE_COMPILER_DIR}/include/freestanding
    ${XBE_COPY_TOOLCHAIN}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_GAME_CONFIGS} ${XBE_COMPILER_DIR}/config
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_COMPILER_HEADERS} ${XBE_COMPILER_DIR}/include/cpu
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_FREESTANDING_HEADERS} ${XBE_COMPILER_DIR}/include/freestanding
    ${XBE_COPY_LAYOUTS}
    VERBATIM)

# x86 to C++ recompiler
file(GLOB XBE_RECOMP_SOURCES CONFIGURE_DEPENDS ${XBE_SDK_DIR}/tools/recomp/*.cpp)
add_executable(xbe_recomp ${XBE_RECOMP_SOURCES})
set_target_properties(xbe_recomp PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${XBE_COMPILER_DIR})
target_include_directories(xbe_recomp PRIVATE ${XBE_SDK_DIR}/runtime ${XBE_SDK_DIR}/tools/recomp)
target_compile_definitions(xbe_recomp PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(xbe_recomp PRIVATE Zydis tomlplusplus::tomlplusplus)

# XDK signature scanner that writes a new title's config
add_executable(xbe_symbols ${XBE_SDK_DIR}/tools/symbols/main.cpp)
target_include_directories(xbe_symbols PRIVATE ${XBE_SDK_DIR}/runtime)
target_compile_definitions(xbe_symbols PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(xbe_symbols PRIVATE Zydis tomlplusplus::tomlplusplus)

set(XBE_IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
if(WIN32)
    list(APPEND XBE_IMGUI_SOURCES ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
         ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp)
endif()

# a file named <name>_linux.cpp is the Linux side of what Windows has in files of its own
file(GLOB XBE_RUNTIME_SOURCES CONFIGURE_DEPENDS ${XBE_SDK_DIR}/runtime/*/*.cpp)
if(WIN32)
    list(FILTER XBE_RUNTIME_SOURCES EXCLUDE REGEX "_linux\\.cpp$")
    # SDL's headers go to the input code alone (it is linked LINK_ONLY)
    set_source_files_properties(${XBE_SDK_DIR}/runtime/core/input.cpp PROPERTIES INCLUDE_DIRECTORIES "${sdl3_SOURCE_DIR}/include")
else()
    list(FILTER XBE_RUNTIME_SOURCES EXCLUDE REGEX
         "/(app/main|app/splash|app/handover|app/game_code|app/system_info|audio/xaudio2|gpu/d3d11|gpu/d3d12|gpu/spirv|xdk/xnet)\\.cpp$")
endif()

# One executable per recompiled image: the SDK runtime, XBE_HOST_SOURCES shared by every image of the game, and
# src/<game_dir> hooks only this image has. The image's code goes to <target>.dll beside it, which the executable delay
# loads: built here from config/<config> (partitions as that config sets them, library = "<target>.dll"), while a
# release leaves it out and the executable builds it from the player's xbe (runtime/app/game_code.cpp, which compiles
# with the same flags). Expects assets/<xbe> and the config's out = "generated/<game_dir>". At run time the game may be
# a disc image instead.
function(add_xbe_image target xbe config partitions game_dir)
    set(GEN ${CMAKE_CURRENT_SOURCE_DIR}/generated/${game_dir})
    set(GEN_SOURCES ${GEN}/x86_func_mapping.cpp)
    math(EXPR last "${partitions} - 1")
    foreach(i RANGE ${last})
        list(APPEND GEN_SOURCES ${GEN}/x86_recomp.${i}.cpp)
    endforeach()
    file(GLOB configs CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/config/*.toml ${XBE_SDK_DIR}/xdk/*/*.toml)
    if(WIN32)
        set(import_library COMMAND ${XBE_LLVM_BIN}/lld-link.exe /lib /machine:x64 /def:${GEN}/imports.def
            /out:${GEN}/code.lib)
    else()
        set(import_library)
    endif()
    add_custom_command(
        OUTPUT ${GEN}/codegen.stamp
        BYPRODUCTS ${GEN_SOURCES} ${GEN}/x86_recomp_shared.h ${GEN}/image_symbols.h ${GEN}/hook_exports.h
                   ${GEN}/exports.def ${GEN}/imports.def
        COMMAND xbe_recomp config/${config} --xdk ${XBE_SDK_DIR}/xdk
        ${import_library}
        COMMAND ${CMAKE_COMMAND} -E touch ${GEN}/codegen.stamp
        DEPENDS xbe_recomp ${configs} ${CMAKE_CURRENT_SOURCE_DIR}/assets/${xbe}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Recompiling ${xbe}"
        VERBATIM)
    add_custom_target(recompile_${target} DEPENDS ${GEN}/codegen.stamp)
    file(GLOB GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/${game_dir}/*.cpp)
    # the xbe's SHA-1: the executable checks the game it finds is the release it was made from
    set(xbe_file ${CMAKE_CURRENT_SOURCE_DIR}/assets/${xbe})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${xbe_file})
    file(SHA1 ${xbe_file} xbe_sha1)
    set(XBE_HASH ${CMAKE_CURRENT_BINARY_DIR}/${target}_xbe.cpp)
    file(CONFIGURE OUTPUT ${XBE_HASH} CONTENT "extern const char kImageSha1[] = \"${xbe_sha1}\";\n")
    if(WIN32)
        add_executable(${target} WIN32 ${XBE_RUNTIME_SOURCES} ${XBE_HOST_SOURCES} ${GAME_SOURCES} ${XBE_IMGUI_SOURCES} ${XBE_HASH})
        add_dependencies(${target} recompile_${target} compiler_files)
        # the import library of what the executable exports to its DLL goes to the compiler folder
        set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON ARCHIVE_OUTPUT_DIRECTORY ${XBE_COMPILER_DIR})
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${XBE_SDK_DIR}/runtime ${GEN})
        target_include_directories(${target} SYSTEM PRIVATE ${imgui_SOURCE_DIR})
        target_compile_options(${target} PRIVATE -fno-strict-aliasing)
        target_compile_definitions(${target} PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
        target_link_libraries(${target} PRIVATE tomlplusplus::tomlplusplus Vulkan::Headers $<LINK_ONLY:SDL3::SDL3-static> d3d11 d3d12 dxgi dxguid d3dcompiler xaudio2 ole32 windowscodecs dbghelp winmm dwmapi ws2_32)
        target_link_libraries(${target} PRIVATE ${GEN}/code.lib delayimp)
        target_link_options(${target} PRIVATE -fuse-ld=lld -g -Wl,/delayload:${target}.dll)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_DXC_DIR}/dxcompiler.dll ${XBE_DXC_DIR}/dxil.dll
                    $<TARGET_FILE_DIR:${target}>)

        # without a C runtime: the executable passes on what the code calls
        add_library(${target}_code SHARED ${GEN_SOURCES})
        set_target_properties(${target}_code PROPERTIES OUTPUT_NAME ${target} CXX_EXTENSIONS OFF)
        set_source_files_properties(${GEN_SOURCES} PROPERTIES GENERATED TRUE)
        add_dependencies(${target}_code recompile_${target})
        target_include_directories(${target}_code PRIVATE ${XBE_SDK_DIR}/runtime ${GEN})
        target_include_directories(${target}_code SYSTEM PRIVATE ${XBE_SDK_DIR}/runtime/cpu/freestanding)
        target_compile_definitions(${target}_code PRIVATE X86_GAME_CODE)
        target_compile_options(${target}_code PRIVATE -fms-compatibility-version=19.40 -O2 -fno-strict-aliasing -nostdinc
            -nostdinc++ -w)
        target_link_libraries(${target}_code PRIVATE ${target})
        target_link_options(${target}_code PRIVATE -fuse-ld=lld -Wl,/noentry,/nodefaultlib,/opt:noicf
            -Wl,/def:${GEN}/exports.def)
        # a stamp from an earlier build on the executable's first start would outrank this DLL
        add_custom_command(TARGET ${target}_code POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_FILE_DIR:${target}_code>/${target}_built.txt)
    else()
        # Linux: the executable exports everything (-rdynamic) and opens <target>.so beside it, whose undefined
        # names (the runtime, the hooks, memcpy, the math and the C++ exception support) bind to the executable's
        add_executable(${target} ${XBE_RUNTIME_SOURCES} ${XBE_HOST_SOURCES} ${GAME_SOURCES} ${XBE_IMGUI_SOURCES} ${XBE_HASH})
        add_dependencies(${target} recompile_${target} compiler_files)
        set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${XBE_SDK_DIR}/runtime ${GEN})
        target_include_directories(${target} SYSTEM PRIVATE ${imgui_SOURCE_DIR} ${dxc_SOURCE_DIR}/include
            ${directx_headers_SOURCE_DIR}/include/directx)
        target_compile_options(${target} PRIVATE -fno-strict-aliasing)
        target_compile_definitions(${target} PRIVATE IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
        target_link_libraries(${target} PRIVATE tomlplusplus::tomlplusplus Vulkan::Headers SDL3::SDL3-static dl pthread)
        target_link_options(${target} PRIVATE -fuse-ld=lld -g)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_DXC_DIR}/libdxcompiler.so ${XBE_DXC_DIR}/libdxil.so
                    $<TARGET_FILE_DIR:${target}>)

        add_library(${target}_code SHARED ${GEN_SOURCES})
        set_target_properties(${target}_code PROPERTIES OUTPUT_NAME ${target} PREFIX "" CXX_EXTENSIONS OFF)
        set_source_files_properties(${GEN_SOURCES} PROPERTIES GENERATED TRUE)
        add_dependencies(${target}_code recompile_${target})
        target_include_directories(${target}_code PRIVATE ${XBE_SDK_DIR}/runtime ${GEN})
        target_include_directories(${target}_code SYSTEM PRIVATE ${XBE_SDK_DIR}/runtime/cpu/freestanding)
        target_compile_definitions(${target}_code PRIVATE X86_GAME_CODE)
        target_compile_options(${target}_code PRIVATE -O2 -fno-strict-aliasing -nostdinc -nostdinc++ -w)
        target_link_options(${target}_code PRIVATE -fuse-ld=lld -nostdlib)
        # the runtime takes the library for its own when it is the newer of the two, so it is linked after the executable
        add_dependencies(${target}_code ${target})
        set_property(TARGET ${target}_code APPEND PROPERTY LINK_DEPENDS $<TARGET_FILE:${target}>)
        add_custom_command(TARGET ${target}_code POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_FILE_DIR:${target}_code>/${target}_built.txt)
    endif()
endfunction()
