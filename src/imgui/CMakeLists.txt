mvx_add_module(ImGui
    SOURCES ImGui.cpp
    PUBLIC_LINK MVX::Graphics imgui::imgui
    PRIVATE_LINK Vulkan::Vulkan)
