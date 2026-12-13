mvx_add_module(Glfw
    SOURCES Glfw.cpp
    PUBLIC_LINK MVX::Graphics MVX::Scene
    PRIVATE_LINK glfw Vulkan::Vulkan)
