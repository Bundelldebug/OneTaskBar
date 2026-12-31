cmake_minimum_required(VERSION 3.20)
project(OneTaskBarNative CXX RC)

# One TaskBar rewritten in C++ on Win32, Direct2D, DirectWrite and DirectComposition.
# Built with the MinGW-w64 (UCRT) toolchain on this machine; see native/README.md.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(OTB_VERSION "10.0.2" CACHE STRING "Native release version")
set(OTB_BUILD_CODE "A1A1" CACHE STRING "Native release build code")
option(OTB_BETA "Build as a beta prerelease" OFF)
set(OTB_ARCHITECTURE "x64" CACHE STRING "x64 (GCC) or arm64 (llvm-mingw, cross-compiled)")
if(OTB_ARCHITECTURE STREQUAL "arm64")
  set(OTB_RUST_OUTPUT "target/aarch64-pc-windows-gnullvm/release")
elseif(OTB_ARCHITECTURE STREQUAL "x64")
  set(OTB_RUST_OUTPUT "target/release")
else()
  message(FATAL_ERROR "OTB_ARCHITECTURE must be x64 or arm64")
endif()
if(OTB_BETA)
  set(OTB_BETA_FLAG 1)
else()
  set(OTB_BETA_FLAG 0)
endif()
if(NOT OTB_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
  message(FATAL_ERROR "OTB_VERSION must have three numeric components")
endif()
set(OTB_VERSION_TUPLE "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")
if(NOT OTB_BUILD_CODE MATCHES "^[A-Z][0-9][A-Z][0-9]$")
  message(FATAL_ERROR "OTB_BUILD_CODE must be a build code such as A1A1")
endif()
set(OTB_PRODUCT "${OTB_VERSION} ${OTB_BUILD_CODE}")
set(OTB_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/res/app.manifest")
configure_file(res/app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app.rc @ONLY)
file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
add_executable(OneTaskBarNative WIN32 ${SOURCES} ${CMAKE_CURRENT_BINARY_DIR}/app.rc)
# C++ only: windres cannot take an include path with a space in it ("One Taskbar").
target_include_directories(OneTaskBarNative PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src>)
# In MinGW `boolean` and `BYTE` are both unsigned char, so windows.foundation.h defines IReference<unsigned char>
# twice; the boolean copy is skipped (this app never uses IReference<boolean>).
target_compile_definitions(OneTaskBarNative PRIVATE $<$<COMPILE_LANGUAGE:CXX>:UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00 ____FIReference_1_boolean_INTERFACE_DEFINED__>)
# The same version is used by the generated resource and the update/feature gates.
set_property(SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/src/system/SoftwareUpdate.cpp APPEND PROPERTY COMPILE_DEFINITIONS "OTB_PRODUCT=\"${OTB_PRODUCT}\"" "OTB_BETA=${OTB_BETA_FLAG}")
target_compile_options(OneTaskBarNative PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unknown-pragmas -Wno-missing-field-initializers -finput-charset=UTF-8 -fexec-charset=UTF-8>)
# No MinGW runtime DLLs next to the executable: everything the C++ runtime needs is linked in.
target_link_options(OneTaskBarNative PRIVATE -static -static-libgcc -static-libstdc++ -municode)
# WinLibs inserts its own manifest through GCC specs. Keep only our PerMonitorV2 manifest; never modify the toolchain.
# Clang has no specs and adds no manifest.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
execute_process(COMMAND ${CMAKE_CXX_COMPILER} -dumpspecs OUTPUT_VARIABLE OTB_GCC_SPECS COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "%{!shared:%:if-exists(default-manifest.o%s)}" "" OTB_GCC_SPECS "${OTB_GCC_SPECS}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/native-manifest.specs "${OTB_GCC_SPECS}")
target_link_options(OneTaskBarNative PRIVATE "-specs=${CMAKE_CURRENT_BINARY_DIR}/native-manifest.specs")
endif()
target_link_libraries(OneTaskBarNative PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/rust/otb_core/${OTB_RUST_OUTPUT}/libotb_core.a synchronization ws2_32 userenv ntdll ole32 oleacc version comctl32 winhttp cfgmgr32 bthprops secur32 bcrypt d3d11 dxgi d2d1 dwrite dcomp windowscodecs dwmapi shcore ole32 oleaut32 uuid user32 gdi32 powrprof comdlg32 winmm
  runtimeobject coremessaging setupapi pdh wlanapi iphlpapi shlwapi propsys crypt32 imm32 wbemuuid xmllite wininet)
