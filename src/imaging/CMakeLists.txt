mvx_add_module(Imaging
    SOURCES VolumeGeometry.cpp ImageVolume.cpp Phantom.cpp VolumeLibrary.cpp NrrdIo.cpp Inflate.cpp BrickedVolume.cpp
    PUBLIC_LINK MVX::Core)
