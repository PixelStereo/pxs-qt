# Lookoutix: a field tool built on pxs-qt in one file. Configure the repository with -DPXS_BUILD_EXAMPLES=ON.
add_executable(Lookoutix main.cpp)
target_link_libraries(Lookoutix PRIVATE pxs::oscclient pxs::midi pxs::dmxnet pxs::dmxview pxs::theme pxs::widgets Qt6::Widgets)
set_target_properties(Lookoutix PROPERTIES WIN32_EXECUTABLE ON MACOSX_BUNDLE ON)
