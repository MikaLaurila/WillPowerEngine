# Assets, the virtual file system and `.pak` archives

## Virtual file system (`vfs/vfs.h`)

Every asset the engine reads (models, textures, fonts, scripts, sounds and music) is named by an **asset path**: a relative, `/`-separated UTF-8 path such as `meshes/helmet.glb`. Paths can't be absolute, and they can't contain empty, `.` or `..` segments, backslashes, colons or control characters. The limit is 255 bytes.

**Hidden files are not the game's.** A file or folder whose name starts with a dot (`.git/`, `.claude/`, `.vscode/`, `.gitignore`) is never an asset: the editor doesn't list it, `wpe_pak` and `wpe_export` leave it out of archives (quietly), and nothing loads it, in development and in exported games alike. So a game folder can be a git repository and hold the Claude skill without either ending up in the shipped game. Keep working files that aren't part of the game (source art, Blockbench projects) in a dot-folder too, for example `.dev/`.

A `WPE_Vfs` maps asset paths onto **mounts**:

- **Directories** (`wpe_vfs_mount_directory`): the usual setup during development. Their files are read live, so hot reload sees changes.
- **Archives** (`wpe_vfs_mount_pak`): the shipped form.

Later mounts override earlier ones. So a patch archive mounted last replaces individual files of the base game, and a development directory mounted over a shipped archive overrides it.

Paths are case-sensitive inside archives. Inside directories, case follows the host file system, which is case-insensitive on Windows. Use lowercase names.

glTF files may refer to their buffers and textures with `..` (for example `../textures/wood.png`), as long as the result stays inside the VFS.

## Asset manager (`assets/asset_manager.h`)

The asset manager loads assets through a VFS, caches them by `(type, path)` and reference-counts them. Each asset is identified by a generational `WPE_AssetHandle`, so a stale handle is detected rather than silently reaching a newer asset.

- `wpe_asset_load(assets, WPE_ASSET_MODEL, "meshes/helmet.glb", &handle)` loads the asset, or returns the cached one, with one more reference.
- `wpe_asset_release` drops a reference. Releasing the last reference destroys the asset.
- Components that reference assets hold their own reference for as long as they exist:
  - mesh renderers and animators (model)
  - colliders (convex and mesh shapes)
  - audio sources (sound)

  The usual pattern is: load, set the handle in the component, add the component, and release your own reference whenever it suits you.
- Assets created in code, such as procedural meshes, are handed over with `wpe_asset_add(assets, type, "procedural/box", model, &handle)`. From then on they behave like loaded ones.
- **Built-in types:** models (glTF/GLB and `.prim` primitives), fonts and images (PNG or JPEG for sprites, `WPE_ASSET_IMAGE`: a texture at full size without mips). The audio module registers sounds (WAV, FLAC, MP3). Games can register their own types from `WPE_ASSET_USER_FIRST` with a load/destroy pair.

**Destroy order:** destroy everything that holds handles first (script host, audio, physics, the ECS world), then the asset manager, then the VFS. If anything still holds a reference at shutdown, a warning names the asset.

## Primitive models (`.prim`)

Simple shapes don't need a 3D package. A `.prim` file is a small JSON description that the model loader turns into a one-mesh model, usable anywhere a glTF model is (meshes, colliders, prefabs, instances):

```json
{"shape": "box", "size": [1, 2, 1], "color": [0.9, 0.55, 0.15], "roughness": 0.4}
{"shape": "sphere", "radius": 0.5, "rings": 12, "segments": 24, "color": [0.2, 0.45, 0.9], "metallic": 0.2}
{"shape": "plane", "size": 60, "segments": 30, "color": [0.3, 0.9, 0.5, 0.35], "double_sided": true}
{"shape": "box", "texture": "textures/bricks.png", "tile": 1, "filter": "nearest"}
{"shape": "box", "texture": "textures/dirt.png", "faces": {"front": {"top": [1, 1, 1], "bottom": [0.25, 0.18, 0.28]}}}
```

| Key | Description |
|---|---|
| `shape` | `"plane"` (XZ, facing +Y), `"box"` or `"sphere"`. Required. |
| `size` | Plane: edge length (1). Box: `[x, y, z]` full extents (`[1, 1, 1]`). |
| `radius`, `rings`, `segments` | Sphere: radius (0.5), latitude rings (12, 2..512) and longitude segments (24, 3..1024). Plane: `segments` per side (1). Box: quads along each axis, one number or `[x, y, z]` (1, 1..1024 each, about a million in all). More of them light a big floor's middle properly (light is worked out per vertex) and let bulges bend it ([scripting.md](scripting.md#bulges-in-the-ground)); a floor scaled to 60 x 6 x 8 m with `[240, 6, 24]` has a vertex every 25 to 33 cm on top. |
| `color` | `[r, g, b]` or `[r, g, b, a]` (sRGB, 0..1; alpha below 1 renders blended). |
| `metallic`, `roughness` | Material (0 and 0.6 by default). |
| `emissive` | `[r, g, b]` glow. |
| `double_sided` | Render back faces too. |
| `texture` | An image (asset path, PNG or JPEG) as the color texture, multiplied by `color`. A missing or broken image is logged and the shape loads untextured. Editing the image doesn't hot-reload the `.prim`; save the `.prim` too. |
| `tile` | Meters per texture repeat (1). Each face takes the texture projected along the axis it faces most (box mapping), so scaling the entity repeats the texture instead of stretching it. 0: the shape's own UVs (the texture once per face). |
| `tile_space` | `"world"` (default): projected from world positions, so neighbouring pieces line up without seams; best for level geometry that stays put (on something that moves, the texture slides). `"object"`: from the shape's own positions times its scale, so the texture moves with it (moving platforms, doors). |
| `faces` | Boxes only: colors per face, multiplying `color` and the texture. Faces are `front` (+Z), `back` (−Z), `left` (−X), `right` (+X), `top` (+Y) and `bottom` (−Y); `sides` sets the four upright ones at once and a named face overrides it. Each is an object with `color` (`[r, g, b]`, white by default), and on upright faces `top` and/or `bottom` (the color along that edge, blending to the other; either one left out takes `color`). Example: a ground box whose camera-facing front darkens from its lip down, so the walkable top reads clearly. The gradient spans the whole face, so it stretches with the entity's Y scale. |
| `filter` | `"linear"` (default) or `"nearest"` (crisp pixel art). A scene's `texture_filter` (or `wpe.set_texture_filter`), when not `"material"`, overrides it. |

Textured boxes are the quick way to block out levels: one box per wall or floor run, scaled to size, with the texture tiling at a fixed density, instead of many small cubes. Slopes can be the same boxes turned (their top tiles a little stretched, by 1/cos of the angle).

Unknown keys and out-of-range values are errors. `assets/meshes/*.prim` has examples.

## Texture blending (glTF `WPE_materials_blend`)

A surface that turns into another, asphalt into gravel or gravel into grass, can fade from one texture to the
other instead of meeting it at a hard seam. A glTF material names a second color texture in the engine's own
extension, and each vertex's alpha says how much of it shows: 0 the material's own `baseColorTexture`, 1 the
blend texture alone, anything between a mix, interpolated across the triangle like any vertex color.

```json
"materials": [{
  "name": "gravel_to_grass",
  "pbrMetallicRoughness": {"baseColorTexture": {"index": 3}},
  "extensions": {"WPE_materials_blend": {"texture": {"index": 5, "scale": [0.5, 0.5], "offset": [0, 0]}}}
}],
"extensionsUsed": ["WPE_materials_blend"]
```

| Key | Description |
|---|---|
| `texture.index` | The glTF texture to blend in (its sampler applies, as for any texture). Required. |
| `texture.scale`, `texture.offset` | `[u, v]`: the blend texture reads UV set 0 times `scale` plus `offset` (`[1, 1]` and `[0, 0]`), so two textures of different sizes can share one set of coordinates: with UVs in base-texture repeats, a blend texture covering twice the ground takes `[0.5, 0.5]`. |

- On a material with blending, the vertex alpha is the blend weight, not opacity: the material's alpha mode
  applies to the textures' own alpha (mixed by the same weight) and its `baseColorFactor` alpha. Vertex RGB
  still multiplies the result, so a generator can fade the tint along with the texture (a brown gravel tint
  into a green grass one) by giving each vertex its own color.
- Both textures read UV set 0, so they share mip selection and the PlayStation-style `affine_textures` warp.
- Keep the extension out of `extensionsRequired`: other glTF viewers then show the base texture alone.
- A malformed extension (not JSON, no `texture.index`, an index out of range) is logged and the material
  loads unblended.

## The `wpe_pak` tool

```bash
wpe_pak create game.pak assets [--level 1..19]   # pack every file below a directory (zstd level, default 9)
wpe_pak list game.pak                             # sizes, compression and CRC-32 of every file
wpe_pak verify game.pak                           # read every file and check its CRC-32
wpe_pak extract game.pak out_dir                  # unpack
```

- Files are packed in sorted path order, so the same input always gives a byte-identical archive.
- Files whose names aren't valid asset paths are reported and skipped.
- Each file is compressed with zstd only when that saves at least 5%. Already-compressed formats (PNG, JPEG, MP3, FLAC) are therefore stored as they are and can be streamed straight from the archive.

Try it with the runtime: `build/bin/wpe_pak create assets.pak assets`, then `build/bin/wpe_runtime --pak assets.pak`. To ship a game as a single executable, use `wpe_export` instead (see [runtime.md](runtime.md#exporting-a-game)).

## `.pak` format, version 1

All integers are little-endian. An archive is a fixed header, then the file data, then an index.

**Header** (40 bytes):

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | Magic `WPE_PAK\0` |
| 8 | 4 | Format version (1) |
| 12 | 4 | Entry count (at most 2^20) |
| 16 | 8 | Index offset (the index is the last thing in the file) |
| 24 | 8 | Index size in bytes (at most 256 MiB) |
| 32 | 4 | CRC-32 of the index bytes |
| 36 | 4 | Reserved (0) |

**Data:** each file's bytes, either stored as they are or as a single zstd frame that records its content size, back to back starting at offset 40.

**Index:** one record per file, sorted by path (bytewise, ascending), with unique paths.

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | Data offset |
| 8 | 8 | Stored size |
| 16 | 8 | Uncompressed size (equal to the stored size when not compressed) |
| 24 | 4 | CRC-32 (IEEE 802.3) of the uncompressed contents |
| 28 | 2 | Flags: bit 0 = zstd; all other bits 0 |
| 30 | 2 | Path length in bytes (1 to 255) |
| 32 | 4 | Reserved (0) |
| 36 | n | Path (UTF-8, no terminator; must be a valid asset path) |

A writer leaves the header zeroed until it has finished writing, so an interrupted write never produces a valid archive.

Readers reject an archive if any of these hold:

- the magic is wrong, or the version is unknown;
- the index checksum doesn't match;
- an offset falls outside the data area;
- a path is invalid, unsorted or duplicated;
- reserved fields aren't zero.

Each file's CRC-32 is checked whenever the whole file is read. Files streamed straight from an archive (stored music) are not checked.

## Embedded archives

An archive can be appended to another file, typically the game runtime, which turns it into a standalone game. The file then ends with a 24-byte trailer:

| Offset from the trailer | Size | Field |
|---|---|---|
| 0 | 8 | File offset of the archive |
| 8 | 8 | Archive size in bytes (the archive ends where the trailer begins) |
| 16 | 8 | Magic `WPE_EMBD` |

`wpe_pak_open()` (and so `wpe_vfs_mount_pak()`) accepts either a plain archive or a file carrying one. Inside, all offsets stay relative to the start of the archive. `wpe_pak_probe()` checks quietly whether a file has either. `wpe_pak_embed(host, archive, out)` writes the combined file; it refuses a host that already carries an archive. Operating systems ignore data appended to an executable, so the program still runs.