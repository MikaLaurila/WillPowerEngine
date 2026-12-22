---
paths:
  - "src/renderer/**"
  - "src/graphics/**"
  - "tests/unit/renderer/**"
  - "tests/golden/**"
---

# Renderer

- **renderer** (`renderer/renderer.h`): pure CPU with no SDL; see AGENTS.md §4.2 for the pipeline.
  - A frame is `begin_frame(clear)` → `submit(draw)…` → `end_frame()`.
  - Uniforms are copied at submit; vertex/index buffers and the program are borrowed until `end_frame`.
  - Clip space follows the OpenGL convention (z in [−w, w]); front faces are counter-clockwise; the framebuffer origin is top-left; colors are `0xAARRGGBB`.
  - Shaders are C functions called concurrently from worker threads; varyings are capped at 32 (`WPE_MAX_VARYINGS`).
  - Output is deterministic across thread counts, and steady-state frames don't allocate; tests enforce both.
  - The rasterizer files are always compiled with `-O2`, even in Debug.
  - Viewports (`wpe_renderer_set_viewport`, split screen): each draw keeps the viewport it was submitted with (`wpe__Draw.viewport`); clip space maps onto it and its pixels are clamped to it (`wpe__setup_triangle`, subdivision measures edges in its pixels). Every frame starts with the whole framebuffer; clears stay whole-frame.
- **renderer textures** (`renderer/texture.h`):
  - Textures are mipmapped, with sRGB-correct mip generation, and have an optional `max_dimension` downscale.
  - For LOD selection, a program sets `uv_derivatives`/`uv_varying`, and the rasterizer then provides exact per-pixel `uv_dx`/`uv_dy`.
  - Shading happens in gamma (sRGB) space.
- **renderer extras:**
  - `WPE_RenderState.depth_only` writes depth only; the fragment shader may be NULL in that mode. This is used for shadow passes.
  - `WPE_RenderState.depth_bias` (pixels, slope-scaled polygon offset, computed per triangle in `wpe__raster_triangle`; the biased depth is written). Meshes pass `WPE_MeshRenderer.depth_bias` (scene key, `wpe.set_depth_bias`) for layers lying on other surfaces.
  - `WPE_DrawDesc.subdivision_levels/edge_pixels` require `program->vertex_lerp`.
  - `wpe_renderer_framebuffer_for_write` returns NULL while a frame is recording.
