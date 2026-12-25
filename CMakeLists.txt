cmake_minimum_required(VERSION 3.21)
project(UsbMonitor VERSION 1.0.0 LANGUAGES CXX)

include(CTest)
add_subdirectory(src/usb)
install(FILES LICENSE DESTINATION share/usb-monitor)
