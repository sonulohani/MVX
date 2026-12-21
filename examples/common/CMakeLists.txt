# Toolkit-independent helpers shared by the native and the Qt Quick examples.

# Surgical-planning demo data.
if(TARGET MVX::Annotation)
    add_library(mvx_example_kneeplan STATIC KneePlan.cpp KneePlan.hpp)
    target_include_directories(mvx_example_kneeplan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(mvx_example_kneeplan PUBLIC MVX::Annotation MVX::Geometry MVX::Core PRIVATE mvx_warnings)
endif()

# Loads NRRD, NIfTI or DICOM depending on the path (header only).
if(TARGET MVX::Imaging)
    add_library(mvx_example_volumefile INTERFACE)
    target_include_directories(mvx_example_volumefile INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(mvx_example_volumefile INTERFACE MVX::Imaging)
    target_compile_definitions(mvx_example_volumefile INTERFACE
        MVX_EXAMPLE_HAS_NIFTI=$<BOOL:${MVX_ENABLE_NIFTI}>
        MVX_EXAMPLE_HAS_DICOM=$<BOOL:${MVX_ENABLE_DICOM}>)
endif()
