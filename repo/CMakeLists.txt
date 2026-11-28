cmake_minimum_required(VERSION 3.20)
project(vesper LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# The DLL is injected into the JVM's working directory, which has no MinGW
# runtime next to it, so libgcc/libstdc++/winpthread must be linked in.
if(MINGW)
    add_link_options(-static -static-libgcc -static-libstdc++)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# ---------------------------------------------------------------- dependencies
set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/third_party/imgui)
add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_compile_definitions(imgui PUBLIC IMGUI_DEFINE_MATH_OPERATORS)
target_link_libraries(imgui PUBLIC opengl32 gdi32 imm32 dwmapi)

set(MINHOOK_DIR ${CMAKE_SOURCE_DIR}/third_party/minhook)
add_library(minhook STATIC
    ${MINHOOK_DIR}/src/buffer.c
    ${MINHOOK_DIR}/src/hook.c
    ${MINHOOK_DIR}/src/trampoline.c
    ${MINHOOK_DIR}/src/hde/hde32.c
    ${MINHOOK_DIR}/src/hde/hde64.c)
target_include_directories(minhook PUBLIC ${MINHOOK_DIR}/include ${MINHOOK_DIR}/src)

# JNI / JVMTI headers are vendored so the project builds without a local JDK.
if(DEFINED ENV{JAVA_HOME} AND EXISTS "$ENV{JAVA_HOME}/include/jni.h")
    set(JNI_DIR "$ENV{JAVA_HOME}/include")
    message(STATUS "Using JDK headers from JAVA_HOME: ${JNI_DIR}")
else()
    set(JNI_DIR ${CMAKE_SOURCE_DIR}/third_party/jni)
    message(STATUS "Using vendored JNI headers: ${JNI_DIR}")
endif()

# ---------------------------------------------------------------- shared layer
file(GLOB VESPER_SHARED_SOURCES
    ${CMAKE_SOURCE_DIR}/src/shared/*.cpp
    ${CMAKE_SOURCE_DIR}/src/shared/gl/*.cpp
    ${CMAKE_SOURCE_DIR}/src/shared/ui/*.cpp)

add_library(vesper_shared STATIC ${VESPER_SHARED_SOURCES})
target_include_directories(vesper_shared PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(vesper_shared PUBLIC imgui opengl32 gdi32 user32 dwmapi shell32)

# ---------------------------------------------------------------- profiler
# Standalone native/JNI profiler. Linked into the client only; the launcher and
# injector keep the default allocator.
add_library(vesper_profiler STATIC
    ${CMAKE_SOURCE_DIR}/src/profiler/profiler.cpp
    ${CMAKE_SOURCE_DIR}/src/profiler/profiler_ui.cpp)
target_include_directories(vesper_profiler PUBLIC ${CMAKE_SOURCE_DIR}/src ${JNI_DIR})
target_link_libraries(vesper_profiler PUBLIC imgui)

add_executable(profiler-selftest
    ${CMAKE_SOURCE_DIR}/src/profiler/selftest.cpp)
target_link_libraries(profiler-selftest PRIVATE vesper_profiler)

# ------------------------------------------------------------------- injector
add_executable(vesper-injector WIN32
    ${CMAKE_SOURCE_DIR}/src/injector/main.cpp
    ${CMAKE_SOURCE_DIR}/src/injector/inject.cpp)
target_link_libraries(vesper-injector PRIVATE vesper_shared psapi advapi32 comdlg32 ole32)
target_link_options(vesper-injector PRIVATE -municode)
set_target_properties(vesper-injector PROPERTIES OUTPUT_NAME "vesper-injector")

# --------------------------------------------------------------------- client
file(GLOB_RECURSE VESPER_CLIENT_SOURCES ${CMAKE_SOURCE_DIR}/src/client/*.cpp)
add_library(vesper-client SHARED ${VESPER_CLIENT_SOURCES})
target_include_directories(vesper-client PRIVATE ${JNI_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(vesper-client PRIVATE vesper_profiler vesper_shared minhook psapi)
set_target_properties(vesper-client PROPERTIES PREFIX "" OUTPUT_NAME "vesper-client")

# ---------------------------------------------------------------------- strata
# Standalone launcher: builds a modified version profile, launches the game
# itself and injects the client into the JVM it started.
add_executable(strata WIN32
    ${CMAKE_SOURCE_DIR}/src/strata/main.cpp
    ${CMAKE_SOURCE_DIR}/src/strata/app.cpp
    ${CMAKE_SOURCE_DIR}/src/strata/mc.cpp
    ${CMAKE_SOURCE_DIR}/src/strata/auth.cpp
    ${CMAKE_SOURCE_DIR}/src/injector/inject.cpp)
target_include_directories(strata PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/third_party)
target_link_libraries(strata PRIVATE vesper_shared psapi advapi32 shell32 winhttp)
target_link_options(strata PRIVATE -municode)

add_custom_command(TARGET strata POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/bin/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/assets ${CMAKE_BINARY_DIR}/bin/assets)

# ------------------------------------------------------------- menu preview
# Dev-only: renders the real in-game menu over a still backdrop so the theme
# can be looked at without a game session.
add_executable(menu-preview WIN32
    ${CMAKE_SOURCE_DIR}/src/preview/menu_preview.cpp
    ${CMAKE_SOURCE_DIR}/src/client/ui/menu.cpp
    ${CMAKE_SOURCE_DIR}/src/client/ui/clickgui.cpp
    ${CMAKE_SOURCE_DIR}/src/client/modules/module_manager.cpp
    ${CMAKE_SOURCE_DIR}/src/client/core/config.cpp)
target_include_directories(menu-preview PRIVATE ${CMAKE_SOURCE_DIR}/src ${JNI_DIR} ${CMAKE_SOURCE_DIR}/third_party)
target_link_libraries(menu-preview PRIVATE vesper_shared)
target_link_options(menu-preview PRIVATE -municode)

add_custom_command(TARGET menu-preview POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/bin/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/assets ${CMAKE_BINARY_DIR}/bin/assets)

# Keep the DLL next to the injector so "inject" finds it without arguments.
add_custom_command(TARGET vesper-client POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:vesper-client> ${CMAKE_BINARY_DIR}/bin/vesper-client.dll)

# --- vesper: shared build contract ---
find_package(JNI QUIET)
set(VESPER_JNI_INCLUDE ${JNI_INCLUDE_DIRS})
if(NOT VESPER_JNI_INCLUDE)
    set(VESPER_JNI_INCLUDE "$ENV{JAVA_HOME}/include" "$ENV{JAVA_HOME}/include/win32")
endif()

add_library(vesper_common INTERFACE)
target_include_directories(vesper_common INTERFACE
    ${VESPER_JNI_INCLUDE}
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/gl
    ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(vesper_common INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN)

foreach(t vesper_shared vesper_profiler vesper-client profiler-selftest
          vesper-injector strata menu-preview)
    if(NOT TARGET ${t})
        message(WARNING "expected target missing: ${t}")
    else()
        target_link_libraries(${t} PRIVATE vesper_common)
    endif()
endforeach()

# hard gate: the payload must export its entry points or the build fails
target_sources(vesper-client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/vesper-client.def)
add_custom_command(TARGET vesper-client POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        -DDLL=$<TARGET_FILE:vesper-client>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/verify_exports.cmake
    VERBATIM)

target_sources(vesper-client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/client/exports.cpp)

