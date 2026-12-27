mvx_add_module(Segmentation
    SOURCES LabelVolume.cpp LabelTable.cpp LabelVolumeLibrary.cpp SegmentationPhantom.cpp
    PUBLIC_LINK MVX::Rendering MVX::Imaging MVX::Volume)
