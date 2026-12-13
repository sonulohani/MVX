mvx_add_module(Scene
    SOURCES Scene.cpp OrbitCamera.cpp
    PUBLIC_LINK MVX::Core
                $<BUILD_INTERFACE:EnTT::EnTT>
                $<INSTALL_INTERFACE:EnTT::EnTT>)
