---
paths:
  - "src/assets/**"
  - "src/vfs/**"
  - "tools/pak/**"
  - "tests/unit/assets/**"
  - "tests/unit/vfs/**"
  - "docs/assets.md"
---

# Assets, asset manager and VFS

- **assets** (`assets/`): `wpe_model_load` (cgltf) produces an immutable `WPE_Model` whose arrays live in an internal arena.
  - Color factors are stored sRGB-encoded.
  - Metallic-roughness inputs are kept and converted per pixel.
  - A texture slot can be NULL if decoding failed; treat it as absent.
  - Unsupported *required* glTF extensions are rejected.
  - Texture blending (`WPE_materials_blend`, docs/assets.md): `WPE_Material.blend` mixes `blend_texture` over the diffuse texture by the vertex alpha (`wpe__diffuse_texel` in material_shader.c, used by the color and masked depth passes), which then stops being opacity. The blend texture reads UV set 0 with its own scale, since mip derivatives and the affine warp follow UV0 only; this costs no varying. A zero-initialized material has `blend` false.
  - `wpe_image_decode` uses stb_image for JPEG and PNG.
  - Fonts: `wpe_font_load` reads magenta-separated glyph sheets and checks for exactly 95 glyphs.
  - cgltf and stb are compiled in `src/assets/third_party/` without engine warnings and allocate through `wpe_alloc`.
- **vfs** (`vfs/vfs.h`, `vfs/pak.h`; format and tool in `docs/assets.md`): asset paths over mounted directories and `.pak` archives; later mounts win. Reads are thread-safe (each read opens its own stream), mounting is not. Validate or normalize user paths with `wpe_vfs_path_is_valid`/`wpe_vfs_path_normalize`. zstd allocates through `wpe_alloc` via `ZSTD_customMem`.
- **asset manager** (`assets/asset_manager.h`): generational, ref-counted `WPE_AssetHandle`s cached by (type, normalized path). Every component that references an asset holds its own reference from its add hook to its remove hook (colliders take it in `on_add` and swap it only if `model` changes before a rebuild). Code-made assets go in with `wpe_asset_add`. A reference left at shutdown is reported as a leak warning. Hot reload (`wpe_asset_manager_reload_changed`) never swaps data under a handle: a changed file loads into a new slot (refs 0 until first taken; freed by the next check if never taken) that takes over the path lookup, and the old slot is `outdated` until its holders release it; caches holding handles swap themselves (`wpe_script_host_refresh_assets`, the engine's sky), and the editor rebuilds the scene from a snapshot.
