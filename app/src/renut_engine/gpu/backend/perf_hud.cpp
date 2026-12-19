// ff13 Switch 2 port (2026-12-20): perf_hud.h.
#include "renut_engine/gpu/backend/perf_hud.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <plume_render_interface.h>

#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/log.h"

#if defined(PLUME_DEKO3D) && defined(__SWITCH__)
#define RENUT_PERF_HUD 1
#include <switch.h>
#include "host_shaders/notice_ps.deko3d.h"
#include "renut_engine/gpu/nx_shaders/prepass_screen.h"
#endif

namespace renut::gpu::perf_hud {

#if RENUT_PERF_HUD
namespace {

constexpr float kFontPx = 20.0f;   // at 720 lines of output; scaled with the output's height
constexpr int32_t kMarginPx = 12;  // from the top right, at 720 lines
constexpr int kPad = 2;            // room for the shadow around each character
constexpr char kChars[] = "0123456789.FPSmsax";
constexpr plume::RenderFormat kFormat = plume::RenderFormat::R8G8B8A8_UNORM;
constexpr plume::RenderFormat kSwapChainFormat = plume::RenderFormat::B8G8R8A8_UNORM;  // video.cpp's
constexpr uint64_t kWindowNs = 500'000'000ull;  // the numbers are those of the last half second

struct Glyph {
  uint32_t x = 0, w = 0;  // in the atlas
  bool present = false;
};

struct Hud {
  bool ready = false;
  std::unique_ptr<plume::RenderShader> ps;
  std::unique_ptr<plume::RenderPipeline> pipeline;
  std::unique_ptr<plume::RenderTexture> texture;
  std::unique_ptr<plume::RenderTextureView> view;
  uint32_t slot = kInvalidDescriptor;
  uint32_t height = 0, margin = kMarginPx, space = 0;
  Glyph glyphs[sizeof(kChars) - 1];
  // L3 + R3
  PadState pad{};
  bool pad_ready = false, sticks_before = false, shown = false;
  // The frames of the current window and the text of the last one.
  uint64_t last_ns = 0, window_start_ns = 0, window_frames = 0, window_max_ns = 0;
  std::string text = "-- FPS";
};
Hud g;

uint64_t NowNs() {
  return uint64_t(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

const Glyph *GlyphOf(char c) {
  const char *p = std::strchr(kChars, c);
  if (!p || !c)
    return nullptr;
  const Glyph &gl = g.glyphs[p - kChars];
  return gl.present ? &gl : nullptr;
}

void CountFrame() {
  const uint64_t now = NowNs();
  if (g.last_ns) {
    const uint64_t dt = now - g.last_ns;
    ++g.window_frames;
    if (dt > g.window_max_ns)
      g.window_max_ns = dt;
  } else {
    g.window_start_ns = now;
  }
  g.last_ns = now;
  const uint64_t span = now - g.window_start_ns;
  if (span >= kWindowNs && g.window_frames) {
    const double fps = double(g.window_frames) * 1e9 / double(span);
    const double avg_ms = double(span) / double(g.window_frames) / 1e6;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%d FPS  %.1f ms  max %d", int(std::lround(fps)), avg_ms,
                  int(std::lround(double(g.window_max_ns) / 1e6)));
    g.text = buf;
    g.window_start_ns = now;
    g.window_frames = 0;
    g.window_max_ns = 0;
  }
}

void ReadSticks() {
  if (!g.pad_ready) {
    padInitializeDefault(&g.pad);  // the handheld controls and player 1, as the game's own input reads them
    g.pad_ready = true;
  }
  padUpdate(&g.pad);
  constexpr uint64_t kSticks = HidNpadButton_StickL | HidNpadButton_StickR;
  const bool sticks = (padGetButtons(&g.pad) & kSticks) == kSticks;
  if (sticks && !g.sticks_before) {
    g.shown = !g.shown;
    RGPU_INFO("[perf hud] {} (L3 + R3)", g.shown ? "shown" : "hidden");
  }
  g.sticks_before = sticks;
}

}  // namespace

void InitLocked(VideoState &s) {
  if (g.ready || !s.device || !s.queue || !s.present_vs || !s.utility_layout)
    return;
  const uint32_t out_h = s.swap_chain && s.swap_chain->getHeight() ? s.swap_chain->getHeight() : 720;
  const float k = float(out_h) / 720.0f;
  g.margin = uint32_t(std::lround(kMarginPx * k));

  // Each character on its own (RasterLine: the text at (pad, pad), the font's line height), side by side.
  std::vector<std::vector<uint8_t>> coverage(sizeof(kChars) - 1);
  std::vector<int> widths(sizeof(kChars) - 1, 0), heights(sizeof(kChars) - 1, 0);
  uint32_t atlas_w = 0, atlas_h = 0;
  {
    PlFontData font{};
    const bool pl = R_SUCCEEDED(plInitialize(PlServiceType_User));
    if (pl && R_SUCCEEDED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) {
      for (size_t i = 0; i + 1 < sizeof(kChars); ++i) {
        if (!nxs::RasterLine(static_cast<const uint8_t *>(font.address), font.size, std::string(1, kChars[i]),
                             kFontPx * k, kPad, coverage[i], widths[i], heights[i]) ||
            widths[i] <= 0 || heights[i] <= 0)
          continue;
        g.glyphs[i] = {atlas_w, uint32_t(widths[i]), true};
        atlas_w += uint32_t(widths[i]);
        atlas_h = std::max(atlas_h, uint32_t(heights[i]));
      }
    }
    if (pl)
      plExit();
  }
  if (!atlas_w || !atlas_h || !GlyphOf('0')) {
    RGPU_INFO("[perf hud] no shared font: the performance counter is off");
    return;
  }
  g.height = atlas_h;
  g.space = std::max(1u, (GlyphOf('0')->w - 2 * kPad) / 2);

  g.ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(notice_ps), "notice_ps");
  if (!g.ps)
    return;
  plume::RenderGraphicsPipelineDesc desc;
  desc.pipelineLayout = s.utility_layout.get();
  desc.vertexShader = s.present_vs.get();
  desc.pixelShader = g.ps.get();
  desc.primitiveTopology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  desc.cullMode = plume::RenderCullMode::NONE;
  desc.renderTargetCount = 1;
  desc.renderTargetFormat[0] = kSwapChainFormat;
  desc.renderTargetBlend[0] = plume::RenderBlendDesc::AlphaBlend();
  desc.depthTargetFormat = plume::RenderFormat::UNKNOWN;
  g.pipeline = s.device->createGraphicsPipeline(desc);

  g.texture = s.device->createTexture(plume::RenderTextureDesc::Texture2D(atlas_w, atlas_h, 1, kFormat));
  g.view = g.texture ? g.texture->createTextureView(plume::RenderTextureViewDesc::Texture2D(kFormat)) : nullptr;
  auto list = s.queue->createCommandList();
  auto fence = s.device->createCommandFence();
  const uint32_t row_texels = (atlas_w + 63) & ~63u;  // 256-byte rows
  auto staging = s.device->createBuffer(plume::RenderBufferDesc::UploadBuffer(uint64_t(row_texels) * atlas_h * 4));
  if (!g.pipeline || !g.view || !list || !fence || !staging) {
    ShutdownLocked(s);
    return;
  }
  g.slot = Video::AllocateTextureSlotLocked();
  if (g.slot == kInvalidDescriptor) {
    ShutdownLocked(s);
    return;
  }
  Video::SetTextureSlotLocked(g.slot, g.texture.get(), g.view.get());

  auto *texels = static_cast<uint8_t *>(staging->map());
  if (!texels) {
    ShutdownLocked(s);
    return;
  }
  std::memset(texels, 0, size_t(row_texels) * atlas_h * 4);
  for (size_t i = 0; i + 1 < sizeof(kChars); ++i) {
    const Glyph &gl = g.glyphs[i];
    if (!gl.present)
      continue;
    for (int y = 0; y < heights[i]; ++y)
      for (int x = 0; x < widths[i]; ++x)
        texels[(size_t(y) * row_texels + gl.x + uint32_t(x)) * 4] = coverage[i][size_t(y) * size_t(widths[i]) + size_t(x)];
  }
  staging->unmap();
  plume::RenderCommandList *cmd = list.get();
  cmd->begin();
  cmd->barriers(plume::RenderBarrierStage::COPY,
                plume::RenderTextureBarrier(g.texture.get(), plume::RenderTextureLayout::COPY_DEST));
  cmd->copyTextureRegion(plume::RenderTextureCopyLocation::Subresource(g.texture.get(), 0, 0),
                         plume::RenderTextureCopyLocation::PlacedFootprint(staging.get(), kFormat, atlas_w, atlas_h, 1,
                                                                           row_texels, 0),
                         0, 0, 0, nullptr);
  cmd->barriers(plume::RenderBarrierStage::GRAPHICS,
                plume::RenderTextureBarrier(g.texture.get(), plume::RenderTextureLayout::SHADER_READ));
  cmd->end();
  const plume::RenderCommandList *lists[] = {cmd};
  s.queue->executeCommandLists(lists, 1, nullptr, 0, nullptr, 0, fence.get());
  s.queue->waitForCommandFence(fence.get());
  g.ready = true;
  RGPU_INFO("[perf hud] ready (L3 + R3): {} characters in a {}x{} atlas at {:.1f} px", sizeof(kChars) - 1, atlas_w,
            atlas_h, kFontPx * k);
}

void ShutdownLocked(VideoState &) {
  g.ready = false;
  if (g.slot != kInvalidDescriptor)
    Video::FreeTextureSlotLocked(g.slot);
  g.slot = kInvalidDescriptor;
  g.view.reset();
  g.texture.reset();
  g.pipeline.reset();
  g.ps.reset();
}

void DrawLocked(VideoState &s, plume::RenderCommandList *cmd, uint32_t out_w, uint32_t out_h) {
  if (!g.ready)
    return;
  CountFrame();
  ReadSticks();
  if (!g.shown || g.margin + g.height > out_h)
    return;
  // The text's width, for its place at the top right.
  int32_t width = 0;
  for (char c : g.text) {
    const Glyph *gl = GlyphOf(c);
    width += gl ? int32_t(gl->w) - kPad : int32_t(g.space);
  }
  int32_t x = int32_t(out_w) - int32_t(g.margin) - width;
  const int32_t y = int32_t(g.margin);
  if (x < 0)
    return;
  cmd->setGraphicsPipelineLayout(s.utility_layout.get());
  cmd->setPipeline(g.pipeline.get());
  cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
  cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
  for (char c : g.text) {
    const Glyph *gl = GlyphOf(c);
    if (!gl) {
      x += int32_t(g.space);
      continue;
    }
    cmd->setViewports(plume::RenderViewport(float(x), float(y), float(gl->w), float(g.height)));
    cmd->setScissors(plume::RenderRect(x, y, x + int32_t(gl->w), y + int32_t(g.height)));
    UtilityPush push{};
    push.scale[0] = push.scale[1] = 1.0f;
    push.translate[0] = float(int32_t(gl->x) - x);  // the shader reads the atlas at the pixel + translate
    push.translate[1] = -float(y);
    push.texture_index = g.slot;
    push.sampler_index = kLinearClampSamplerSlot;
    push.param0 = 1.0f;
    cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
    cmd->drawInstanced(3, 1, 0, 0);
    x += int32_t(gl->w) - kPad;
  }
  // The rest of the present draws over the whole output again.
  cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(out_w), float(out_h)));
  cmd->setScissors(plume::RenderRect(0, 0, int32_t(out_w), int32_t(out_h)));
}

#else

void InitLocked(VideoState &) {}
void ShutdownLocked(VideoState &) {}
void DrawLocked(VideoState &, plume::RenderCommandList *, uint32_t, uint32_t) {}

#endif

}  // namespace renut::gpu::perf_hud
