qt_add_executable(mvx_example_nrrd_viewer main.cpp VolumeController.cpp VolumeController.hpp)
set_target_properties(mvx_example_nrrd_viewer PROPERTIES AUTOMOC ON)
qt_add_resources(mvx_example_nrrd_viewer "nrrd_viewer_qml"
    PREFIX "/nrrdviewer" FILES viewer.qml)
target_compile_definitions(mvx_example_nrrd_viewer PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_example_nrrd_viewer PRIVATE MVX::QtQuick MVX::Volume MVX::Imaging mvx_example_volumefile mvx_warnings)
