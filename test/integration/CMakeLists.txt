cmake_minimum_required(VERSION 3.21)
project(pxs_qt_integration LANGUAGES CXX)

enable_testing()

set(PXS_AV_AUDIO OFF)
set(PXS_AV_SYPHON OFF)
set(PXS_AV_SPOUT OFF)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../../pxs-av" pxs-av EXCLUDE_FROM_ALL)

set(PXS_BUILD_TESTS ON)
add_subdirectory(../.. pxs-qt)

if(NOT TARGET pxs::atc)
    message(FATAL_ERROR "ATC integration requires Qt Multimedia, pxs-core::audio, and the pxs-av NDI and OMT targets.")
endif()
