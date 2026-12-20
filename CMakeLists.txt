cmake_minimum_required(VERSION 3.22)

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

# cpp mode
# set(CMAKE_CXX_STANDARD 14)
# set(CMAKE_CXX_STANDARD_REQUIRED ON)
# set(CMAKE_CXX_EXTENSIONS OFF)

# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME miniproject)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings (C, C++, and Assembly enabled)
# project(${CMAKE_PROJECT_NAME} C CXX ASM) # cpp mode
project(${CMAKE_PROJECT_NAME} C ASM)
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for C, C++, and ASM languages
# enable_language(C CXX ASM) # cpp mode
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Gather all Edge Impulse SDK & TFLite model source files
# file(GLOB_RECURSE EI_SOURCES
#     "EdgeImpulse/edge-impulse-sdk/*.c"
#     "EdgeImpulse/edge-impulse-sdk/*.cpp"
#     "EdgeImpulse/edge-impulse-sdk/*.cc"
#     "EdgeImpulse/tflite-model/*.cpp"
# )

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    Libs/CMSIS_DSP
    Drivers/CMSIS/DSP/Include
)

# Add include paths for Edge Impulse
# target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
#     "EdgeImpulse"
#     "EdgeImpulse/edge-impulse-sdk"
#     "EdgeImpulse/model-parameters"
#     "EdgeImpulse/tflite-model"
# )

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Core/Src/test_mics.c
    # Core/Src/ei_wrapper.cpp    
    # Core/Src/barchart.c
    # Core/Src/configuration_handler.c
    # Core/Src/run_mode.c
    # Core/Src/audio_dsp.c
    # Core/Src/profiling.c
    Core/Src/task.c

    # libs
    # Drivers/CMSIS/DSP/Source/TransformFunctions/arm_rfft_fast_f32.c
    # Drivers/CMSIS/DSP/Source/TransformFunctions/arm_rfft_fast_init_f32.c
    # Drivers/CMSIS/DSP/Source/TransformFunctions/arm_cfft_f32.c
    # Drivers/CMSIS/DSP/Source/TransformFunctions/arm_cfft_radix8_f32.c
    # Drivers/CMSIS/DSP/Source/TransformFunctions/arm_bitreversal2.S
    # Drivers/CMSIS/DSP/Source/ComplexMathFunctions/arm_cmplx_mag_f32.c
    # Drivers/CMSIS/DSP/Source/CommonTables/arm_common_tables.c
    # Drivers/CMSIS/DSP/Source/CommonTables/arm_const_structs.c
)

# Keep strict warnings for C, disable C++ exceptions/RTTI to save Flash & RAM
target_compile_options(${CMAKE_PROJECT_NAME} PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-O2 -Wall -Wextra -Wpedantic>
    # $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>
    # $<$<COMPILE_LANGUAGE:CXX>:-O2 -fno-exceptions -fno-rtti>
)

# Enable float support in printf() for probability scores
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE
    -u _printf_float
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
    ARM_MATH_CM4
    __FPU_PRESENT=1U
)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
    "${CMAKE_CURRENT_LIST_DIR}/Libs/CMSIS_DSP/libarm_cortexM4lf_math.a"
    # "${CMAKE_SOURCE_DIR}/Drivers/CMSIS/DSP/Lib/GCC/libarm_cortexM4lf_math.a"
)