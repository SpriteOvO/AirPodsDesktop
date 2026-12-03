# Route C prototype (Docs/Research/AapAccess.md section 8). Standalone: not part of the
# AirPodsDesktop build graph and not linked into any product target.
cmake_minimum_required(VERSION 3.20)
project(ApdHciBridge LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "ApdHciBridge is Windows-only")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    # Same remap as the main project: MSVC's <format> needs /std:c++latest.
    add_compile_options(/std:c++latest /W4 /permissive- /utf-8)
endif()

# Pure, platform-independent codecs (the future apd_usbip library).
add_library(apd_usbip STATIC
    Source/UsbIpProtocol.cpp
    Source/UsbDescriptors.cpp
    Source/HciTrace.cpp
    Source/HciCommandGate.cpp
    Source/AapInjector.cpp
    Source/AapPipeProtocol.cpp
    Source/ScoPacer.cpp
    Source/IsoPacing.cpp
    Source/ScoDiagnostics.cpp
)
target_include_directories(apd_usbip PUBLIC Source)

add_executable(ApdHciBridge
    Source/Main.cpp
    Source/WinUsbDevice.cpp
    Source/UsbIpServer.cpp
    Source/LoopbackListener.cpp
    Source/AapPipeServer.cpp
)
target_compile_definitions(ApdHciBridge PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_link_libraries(ApdHciBridge PRIVATE apd_usbip winusb setupapi cfgmgr32 ws2_32 iphlpapi advapi32)

enable_testing()
add_executable(UsbIpProtocolTests Tests/UsbIpProtocolTests.cpp)
target_link_libraries(UsbIpProtocolTests PRIVATE apd_usbip)
add_test(NAME UsbIpProtocolTests COMMAND UsbIpProtocolTests)
add_executable(HciTraceTests Tests/HciTraceTests.cpp)
target_link_libraries(HciTraceTests PRIVATE apd_usbip)
add_test(NAME HciTraceTests COMMAND HciTraceTests)
add_executable(HciCommandGateTests Tests/HciCommandGateTests.cpp)
target_link_libraries(HciCommandGateTests PRIVATE apd_usbip)
add_test(NAME HciCommandGateTests COMMAND HciCommandGateTests)
add_executable(AapInjectorTests Tests/AapInjectorTests.cpp)
target_link_libraries(AapInjectorTests PRIVATE apd_usbip)
add_test(NAME AapInjectorTests COMMAND AapInjectorTests)
add_executable(AapPipeTests Tests/AapPipeTests.cpp)
target_link_libraries(AapPipeTests PRIVATE apd_usbip)
add_test(NAME AapPipeTests COMMAND AapPipeTests)
add_executable(ScoPacerTests Tests/ScoPacerTests.cpp)
target_link_libraries(ScoPacerTests PRIVATE apd_usbip)
add_test(NAME ScoPacerTests COMMAND ScoPacerTests)
add_executable(IsoPacingTests Tests/IsoPacingTests.cpp)
target_link_libraries(IsoPacingTests PRIVATE apd_usbip)
add_test(NAME IsoPacingTests COMMAND IsoPacingTests)
add_executable(ScoDiagnosticsTests Tests/ScoDiagnosticsTests.cpp)
target_link_libraries(ScoDiagnosticsTests PRIVATE apd_usbip)
add_test(NAME ScoDiagnosticsTests COMMAND ScoDiagnosticsTests)
