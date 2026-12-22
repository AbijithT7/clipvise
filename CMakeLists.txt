cmake_minimum_required(VERSION 3.20)
project(clipvise CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # one file, without the Visual C++ runtime
add_compile_options(/W4 /WX /utf-8 /permissive- /guard:cf /EHsc)
add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000006)

add_executable(clipvise WIN32 src/main.cpp src/squeeze.cpp src/plan.cpp src/clipvise.rc)
target_link_libraries(clipvise PRIVATE d2d1 dwrite dwmapi windowscodecs ole32 shell32 comdlg32 mfplat mfreadwrite mfuuid mf propsys windowsapp)
# Windows without its media features (the N editions) must still show the window and say so
target_link_libraries(clipvise PRIVATE delayimp)
target_link_options(clipvise PRIVATE /MANIFEST:NO /guard:cf /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /DELAYLOAD:mf.dll)

add_executable(tests tests/tests.cpp src/plan.cpp)
enable_testing()
add_test(NAME tests COMMAND tests)
