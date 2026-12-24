#pragma once

namespace sokoban {

class VulkanRenderer;

// Everything the renderer counted in its last frame, and how long its phases
// took.
void drawRenderStats(const VulkanRenderer& renderer);

} // namespace sokoban
