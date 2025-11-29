cmake_minimum_required(VERSION 3.15)
project(TinyPlayer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Set build type to Release if not specified
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Find FFmpeg components
set(FFMPEG_ROOT "${CMAKE_SOURCE_DIR}/ffmpeg")
set(FFMPEG_INCLUDE_DIR "${FFMPEG_ROOT}/include")
set(FFMPEG_LIB_DIR "${FFMPEG_ROOT}/lib")

# FFmpeg libraries (matching ffplay's dependencies)
set(FFMPEG_LIBS
    ${FFMPEG_LIB_DIR}/avformat.lib
    ${FFMPEG_LIB_DIR}/avcodec.lib
    ${FFMPEG_LIB_DIR}/avutil.lib
    ${FFMPEG_LIB_DIR}/swscale.lib
    ${FFMPEG_LIB_DIR}/swresample.lib
    ${FFMPEG_LIB_DIR}/avfilter.lib  # Added for filtering capabilities (like ffplay uses)
    ${FFMPEG_LIB_DIR}/avdevice.lib  # Added for completeness (available but optional)
)

# SDL3 configuration
set(SDL3_ROOT "${CMAKE_SOURCE_DIR}/SDL3-3.2.26-win32-x64")

# Try different SDL3 directory structures
# Structure 1: Direct include/lib (MSVC or some MinGW builds)
# Structure 2: x86_64-w64-mingw32 subdirectory (MinGW 64-bit)
# Structure 3: i686-w64-mingw32 subdirectory (MinGW 32-bit)

set(SDL3_INCLUDE_DIR "")
set(SDL3_LIB_DIR "")
set(SDL3_LIB "")

# Check for direct structure (MSVC)
if(EXISTS "${SDL3_ROOT}/include/SDL3/SDL.h")
    set(SDL3_INCLUDE_DIR "${SDL3_ROOT}/include")
    set(SDL3_LIB_DIR "${SDL3_ROOT}/lib")
    if(EXISTS "${SDL3_LIB_DIR}/SDL3.lib")
        set(SDL3_LIB "${SDL3_LIB_DIR}/SDL3.lib")
        message(STATUS "Found SDL3 (MSVC/direct structure)")
    endif()
endif()

# Check for MinGW x64 structure
if(NOT SDL3_INCLUDE_DIR AND EXISTS "${SDL3_ROOT}/x86_64-w64-mingw32/include/SDL3/SDL.h")
    set(SDL3_INCLUDE_DIR "${SDL3_ROOT}/x86_64-w64-mingw32/include")
    set(SDL3_LIB_DIR "${SDL3_ROOT}/x86_64-w64-mingw32/lib")
    if(EXISTS "${SDL3_LIB_DIR}/libSDL3.dll.a")
        set(SDL3_LIB "${SDL3_LIB_DIR}/libSDL3.dll.a")
        message(STATUS "Found SDL3 (MinGW x64 structure)")
    endif()
endif()

# Check for MinGW i686 structure
if(NOT SDL3_INCLUDE_DIR AND EXISTS "${SDL3_ROOT}/i686-w64-mingw32/include/SDL3/SDL.h")
    set(SDL3_INCLUDE_DIR "${SDL3_ROOT}/i686-w64-mingw32/include")
    set(SDL3_LIB_DIR "${SDL3_ROOT}/i686-w64-mingw32/lib")
    if(EXISTS "${SDL3_LIB_DIR}/libSDL3.dll.a")
        set(SDL3_LIB "${SDL3_LIB_DIR}/libSDL3.dll.a")
        message(STATUS "Found SDL3 (MinGW i686 structure)")
    endif()
endif()

# Verify we found everything
if(NOT SDL3_INCLUDE_DIR OR NOT SDL3_LIB)
    message(FATAL_ERROR "")
    message(FATAL_ERROR "SDL3 development files not found!")
    message(FATAL_ERROR "")
    message(FATAL_ERROR "Checked locations:")
    message(FATAL_ERROR "  ${SDL3_ROOT}/include/SDL3/SDL.h")
    message(FATAL_ERROR "  ${SDL3_ROOT}/x86_64-w64-mingw32/include/SDL3/SDL.h")
    message(FATAL_ERROR "  ${SDL3_ROOT}/i686-w64-mingw32/include/SDL3/SDL.h")
    message(FATAL_ERROR "")
    message(FATAL_ERROR "Please ensure SDL3 development package is extracted to:")
    message(FATAL_ERROR "  ${SDL3_ROOT}")
    message(FATAL_ERROR "")
endif()

# Include directories
include_directories(${FFMPEG_INCLUDE_DIR})
include_directories(${SDL3_INCLUDE_DIR})

# Add executable
add_executable(${PROJECT_NAME} video_player.cpp)

# Link libraries
target_link_libraries(${PROJECT_NAME} ${FFMPEG_LIBS})
target_link_libraries(${PROJECT_NAME} ${SDL3_LIB})

# Windows-specific settings
if(WIN32)
    # Copy DLLs to output directory
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FFMPEG_ROOT}/bin/avformat-62.dll"
            "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FFMPEG_ROOT}/bin/avcodec-62.dll"
            "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FFMPEG_ROOT}/bin/avutil-60.dll"
            "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FFMPEG_ROOT}/bin/swscale-9.dll"
            "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FFMPEG_ROOT}/bin/swresample-6.dll"
            "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FFMPEG_ROOT}/bin/avfilter-11.dll"
            "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FFMPEG_ROOT}/bin/avdevice-62.dll"
            "${CMAKE_BINARY_DIR}"
    )
    
    # Copy SDL3 DLL if it exists (check multiple possible locations)
    if(EXISTS "${SDL3_ROOT}/SDL3.dll")
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SDL3_ROOT}/SDL3.dll"
                "${CMAKE_BINARY_DIR}"
        )
    elseif(EXISTS "${SDL3_ROOT}/x86_64-w64-mingw32/bin/SDL3.dll")
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SDL3_ROOT}/x86_64-w64-mingw32/bin/SDL3.dll"
                "${CMAKE_BINARY_DIR}"
        )
    elseif(EXISTS "${SDL3_ROOT}/i686-w64-mingw32/bin/SDL3.dll")
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SDL3_ROOT}/i686-w64-mingw32/bin/SDL3.dll"
                "${CMAKE_BINARY_DIR}"
        )
    endif()
    
    # Set subsystem to console for MSVC only (MinGW doesn't use this flag)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        set_target_properties(${PROJECT_NAME} PROPERTIES
            LINK_FLAGS "/SUBSYSTEM:CONSOLE"
        )
    endif()
    
    # Copy MinGW runtime DLLs if using MinGW (GNU compiler on Windows)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND WIN32)
        # Find MinGW bin directory from compiler path
        get_filename_component(MINGW_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
        
        # List of MinGW runtime DLLs that might be needed
        set(MINGW_DLLS
            "libgcc_s_seh-1.dll"
            "libwinpthread-1.dll"
            "libstdc++-6.dll"
        )
        
        # Copy each DLL if it exists
        foreach(DLL ${MINGW_DLLS})
            set(DLL_PATH "${MINGW_BIN_DIR}/${DLL}")
            if(EXISTS "${DLL_PATH}")
                add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${DLL_PATH}"
                        "${CMAKE_BINARY_DIR}"
                    COMMENT "Copying ${DLL}"
                )
                message(STATUS "Will copy MinGW DLL: ${DLL}")
            else()
                message(WARNING "MinGW DLL not found: ${DLL_PATH}")
            endif()
        endforeach()
    endif()
endif()

# Print configuration
message(STATUS "FFmpeg include: ${FFMPEG_INCLUDE_DIR}")
message(STATUS "FFmpeg libs: ${FFMPEG_LIB_DIR}")
message(STATUS "SDL3 include: ${SDL3_INCLUDE_DIR}")
message(STATUS "SDL3 lib: ${SDL3_LIB}")
message(STATUS "")
message(STATUS "Configuration complete. Ready to build!")

