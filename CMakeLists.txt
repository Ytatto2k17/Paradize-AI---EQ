cmake_minimum_required(VERSION 3.22)
project(ParadizeAIEQ VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(ParadizeAIEQ
    PRODUCT_NAME "Paradize AI EQ"
    COMPANY_NAME "Paradize"
    PLUGIN_MANUFACTURER_CODE Prdz
    PLUGIN_CODE Paie
    FORMATS VST3
    VST3_CATEGORIES Fx EQ)
target_sources(ParadizeAIEQ PRIVATE Source/Plugin.cpp)
target_compile_definitions(ParadizeAIEQ PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(ParadizeAIEQ PRIVATE juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

enable_testing()
add_executable(dsp_tests Tests/dsp_tests.cpp)
add_test(NAME dsp COMMAND dsp_tests)
