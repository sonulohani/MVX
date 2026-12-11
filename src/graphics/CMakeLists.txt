mvx_add_module(Graphics
    SOURCES GraphicsContext.cpp ShaderLoader.cpp OffscreenTarget.cpp
    PUBLIC_LINK MVX::Core Qt6::Gui Qt6::GuiPrivate
    PRIVATE_LINK Vulkan::Headers)
