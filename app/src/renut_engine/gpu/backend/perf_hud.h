// ff13 Switch 2 port (2026-12-20): the performance counter, shown and hidden with L3 + R3 (both sticks pressed in, as
// Trishula and MGR's ports do): frames per second, the average frame time and the longest frame of the last half
// second, at the top right. Drawn by the GPU like the "Compiling shaders..." notice (compile_notice.h): the digits and
// letters rasterised once from the system's font into a small atlas, one draw per character at each present.
#pragma once

#include <cstdint>

namespace plume {
class RenderCommandList;
}

namespace renut::gpu {
struct VideoState;

namespace perf_hud {

// After the present pipeline is built; caller holds s.mutex. Failure leaves the counter off.
void InitLocked(VideoState &s);
// Before the device goes; caller holds s.mutex and has waited for the GPU.
void ShutdownLocked(VideoState &s);
// In PresentLocked with the back buffer bound, once per present: counts the frame, reads L3 + R3, draws when shown.
void DrawLocked(VideoState &s, plume::RenderCommandList *cmd, uint32_t out_w, uint32_t out_h);

}  // namespace perf_hud
}  // namespace renut::gpu
