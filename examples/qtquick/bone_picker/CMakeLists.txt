qt_add_executable(mvx_example_bone_picker main.cpp BonePicker.cpp BonePicker.hpp)
set_target_properties(mvx_example_bone_picker PROPERTIES AUTOMOC ON)
qt_add_resources(mvx_example_bone_picker "bone_picker_qml"
    PREFIX "/bonepicker" FILES viewer.qml)
target_compile_definitions(mvx_example_bone_picker PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_example_bone_picker PRIVATE MVX::QtQuick MVX::Medical mvx_warnings)
