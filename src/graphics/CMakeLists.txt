mvx_add_module(Graphics
    SOURCES
        GraphicsContext.cpp
        ShaderLoader.cpp
        OffscreenTarget.cpp
        vulkan/VkDevice.cpp
        vulkan/VkResources.cpp
        vulkan/VkCommands.cpp
        vulkan/VkSwapChain.cpp
    PUBLIC_LINK MVX::Core Vulkan::Headers
    PRIVATE_LINK Vulkan::Vulkan)
