# TODO

Engine work we've agreed on but not started yet. When an item is done, record it under `## [Unreleased]` in CHANGELOG.md and delete it here.

## Next
- **Soul fire:** stylized flames that lean and trail with movement: the dullahan's neck, torches, burning enemies.
- **Mist wisps:** soft drifting fog. Soft particles turn into dots under the scene's dithering, so it needs a way of its own.

## Ideas for later
From [Eteru-ThreeJS-VFX](https://github.com/SunneV/Eteru-ThreeJS-VFX), which only gave us the ideas; we'd write our own:
- **Ground shockwave:** a ring expanding over the ground. The ripple across the screen (the `shockwave` post effect) and particle rings (`disk_edge` with `outward`) are there already.
- **Effect sequences:** a timeline asset with named phases that fires particles, slashes, trails, sounds, shakes and flashes from a seed. One call plays the whole effect.
- **Cel-shaded looks:** cel bands (flat shading steps), ink outlines (from depth and normal edges) over a glow, and a "stepped" option that updates effects at 15 fps.
