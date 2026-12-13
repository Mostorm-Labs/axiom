cmake_minimum_required(VERSION 3.30)
project(AxiomDllConsumer LANGUAGES C CXX)
find_package(AxiomSDK CONFIG REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/example.cmake")
