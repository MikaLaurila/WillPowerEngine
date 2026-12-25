# TODO

Engine work we've agreed on but not started yet. When an item is done, record it under `## [Unreleased]` in CHANGELOG.md and delete it here.

## Next
- **Mist wisps:** soft drifting fog. Soft particles turn into dots under the scene's dithering, so it needs a way of its own.

## Ideas for later
From [Eteru-ThreeJS-VFX](https://github.com/SunneV/Eteru-ThreeJS-VFX), which only gave us the ideas; we'd write our own:
- **Effect sequences:** a timeline asset with named phases that fires particles, slashes, trails, sounds, shakes and flashes from a seed. One call plays the whole effect.
- **Cel-shaded looks:** cel bands (flat shading steps), ink outlines (from depth and normal edges) over a glow, and a "stepped" option that updates effects at 15 fps.
