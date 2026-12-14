#include "engine/render/VulkanDiagnostics.hpp"

#include "engine/Log.hpp"
#include "engine/text/ShellText.hpp"

#include <SDL3/SDL.h>

namespace sokoban {

std::optional<VulkanFailure> vulkanFailureForResult(VkResult result)
{
    switch (result) {
    case VK_ERROR_DEVICE_LOST:
        return VulkanFailure::DeviceLost;
    case VK_ERROR_SURFACE_LOST_KHR:
        return VulkanFailure::SurfaceLost;
    default:
        return std::nullopt;
    }
}

std::string_view vulkanFailureTitle(VulkanFailure failure)
{
    switch (failure) {
    case VulkanFailure::DeviceLost:
        return tr(ShellText::GraphicsDeviceLostTitle);
    case VulkanFailure::SurfaceLost:
        return tr(ShellText::GraphicsSurfaceLostTitle);
    case VulkanFailure::UnsupportedHardware:
        return tr(ShellText::GraphicsUnsupportedTitle);
    }
    return tr(ShellText::GraphicsErrorTitle);
}

std::string_view vulkanFailureMessage(VulkanFailure failure)
{
    switch (failure) {
    case VulkanFailure::DeviceLost:
        return tr(ShellText::GraphicsDeviceLostMessage);
    case VulkanFailure::SurfaceLost:
        return tr(ShellText::GraphicsSurfaceLostMessage);
    case VulkanFailure::UnsupportedHardware:
        return tr(ShellText::GraphicsUnsupportedMessage);
    }
    return tr(ShellText::GraphicsErrorMessage);
}

void showVulkanFailureDialog(SDL_Window* window, VulkanFailure failure) noexcept
{
    const std::string_view title = vulkanFailureTitle(failure);
    const std::string_view message = vulkanFailureMessage(failure);
    if (!SDL_ShowSimpleMessageBox(
            SDL_MESSAGEBOX_ERROR,
            title.data(),
            message.data(),
            window)) {
        log::warning(log::Category::Rendering)
            << "Could not show graphics failure dialog: " << SDL_GetError();
    }
}

} // namespace sokoban
