cmake_minimum_required(VERSION 3.20)
project(OneTaskBarNative CXX RC)

# One TaskBar rewritten in C++ on Win32, Direct2D, DirectWrite and DirectComposition.
# Built with the MinGW-w64 (UCRT) toolchain on this machine; see native/README.md.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
add_executable(OneTaskBarNative WIN32 ${SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/res/app.rc)
# C++ only: windres cannot take an include path with a space in it ("One Taskbar").
target_include_directories(OneTaskBarNative PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src>)
# In MinGW `boolean` and `BYTE` are both unsigned char, so windows.foundation.h defines IReference<unsigned char>
# twice; the boolean copy is skipped (this app never uses IReference<boolean>).
target_compile_definitions(OneTaskBarNative PRIVATE $<$<COMPILE_LANGUAGE:CXX>:UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00 ____FIReference_1_boolean_INTERFACE_DEFINED__>)
# The version shown and compared by the update check follows the C# product version.
set(OTB_ASSEMBLY ${CMAKE_CURRENT_SOURCE_DIR}/../src/AssemblyInfo.cs)
file(STRINGS ${OTB_ASSEMBLY} OTB_PRODUCT_LINE REGEX "AssemblyInformationalVersion")
string(REGEX REPLACE ".*AssemblyInformationalVersion\\(\"([^\"]*)\"\\).*" "\\1" OTB_PRODUCT "${OTB_PRODUCT_LINE}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${OTB_ASSEMBLY})
set_property(SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/src/system/SoftwareUpdate.cpp APPEND PROPERTY COMPILE_DEFINITIONS "OTB_PRODUCT=\"${OTB_PRODUCT}\"")
target_compile_options(OneTaskBarNative PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unknown-pragmas -Wno-missing-field-initializers -finput-charset=UTF-8 -fexec-charset=UTF-8>)
# No MinGW runtime DLLs next to the executable: everything the C++ runtime needs is linked in.
target_link_options(OneTaskBarNative PRIVATE -static -static-libgcc -static-libstdc++ -municode)
target_link_libraries(OneTaskBarNative PRIVATE ole32 version comctl32 winhttp cfgmgr32 bthprops secur32 d3d11 dxgi d2d1 dwrite dcomp windowscodecs dwmapi shcore ole32 oleaut32 uuid user32 gdi32 powrprof comdlg32 winmm
  runtimeobject coremessaging wlanapi iphlpapi shlwapi propsys crypt32 imm32 wbemuuid xmllite taskschd)
