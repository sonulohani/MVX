set(_imaging_sources VolumeGeometry.cpp ImageVolume.cpp Phantom.cpp VolumeLibrary.cpp NrrdIo.cpp Inflate.cpp
    BrickedVolume.cpp)
if(MVX_ENABLE_NIFTI)
    list(APPEND _imaging_sources NiftiIo.cpp)
endif()
if(MVX_ENABLE_DICOM)
    list(APPEND _imaging_sources DicomIo.cpp)
endif()

mvx_add_module(Imaging
    SOURCES ${_imaging_sources}
    PUBLIC_LINK MVX::Core)
