cmake_minimum_required(VERSION 3.22)
project(PersaArp VERSION 1.2)
set(CMAKE_CXX_STANDARD 17)
# no Visual C++ redistributable needed on the target PC
cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(PersaArp
  PRODUCT_NAME "VAHID Arranger"
  COMPANY_NAME "MyStudio"
  PLUGIN_MANUFACTURER_CODE Mstd
  PLUGIN_CODE Parp
  FORMATS VST3 Standalone
  ICON_BIG ${CMAKE_CURRENT_SOURCE_DIR}/Source/icon.png
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT TRUE
  IS_MIDI_EFFECT FALSE
  VST3_CATEGORIES Instrument Generator)
juce_add_binary_data(Logo SOURCES Source/logo.png Source/regular.ttf Source/bold.ttf Source/fa.ttf Source/fabold.ttf Source/sign.png Source/display.ttf Source/inter.otf Source/interbold.otf)
target_sources(PersaArp PRIVATE Source/Plugin.cpp)
target_compile_definitions(PersaArp PUBLIC JUCE_USE_MP3AUDIOFORMAT=1 JUCE_WEB_BROWSER=0 JUCE_PLUGINHOST_VST3=1 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(PersaArp PRIVATE juce::juce_audio_utils Logo PUBLIC juce::juce_recommended_config_flags)
if(MSVC)
  target_compile_options(PersaArp PRIVATE /utf-8 /bigobj)
endif()
