cmake_minimum_required(VERSION 3.24)
project(FormulaForceEXDevelopmentCheck LANGUAGES CXX)

add_executable(fex_devcheck main.cpp)
target_compile_features(fex_devcheck PRIVATE cxx_std_20)
target_compile_definitions(fex_devcheck PRIVATE UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800)
target_compile_options(fex_devcheck PRIVATE /W4 /WX)
target_link_libraries(fex_devcheck PRIVATE hid setupapi dinput8 dxguid ole32)

enable_testing()
add_test(NAME windows_hid_directinput_sdk COMMAND fex_devcheck)
