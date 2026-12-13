add_executable(mvx_native_bone_picker main.cpp BonePicker.cpp BonePicker.hpp)
target_compile_definitions(mvx_native_bone_picker PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_native_bone_picker PRIVATE mvx_native_common MVX::Medical mvx_warnings)
