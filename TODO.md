# TODO

Engine work we've agreed on but not started yet. When an item is done, record it under `## [Unreleased]` in CHANGELOG.md and delete it here.

## Next (agreed 2026-12-18)

### Lightning arcs
- Branching bolts between two points (or entities): split the line in two and bend the midpoint at random, again and again, with forks branching off.
- Settings: thickness, branch count, "voltage" (how jagged and bright), flicker rate (a new random shape every N ms), color.
- Draw them as camera-facing ribbons through the billboard shader, like trails and slashes. Use additive blending so bloom lights them up.
- Use cases: Tesla coils (arcs jumping between brass terminals), chain lightning, sparking machinery.
- Needs: a component with scene key and editor inspector, a `wpe.*` script API, docs, `api_tour.luau`, and a test.

### Dissolve
- Each mesh gets a dissolve amount from 0 to 1. A noise threshold eats the mesh away, with a glowing edge (edge width and color) along the cut.
- Goes in the material shader, color and depth passes, so dissolved pixels cast no shadow. Mind the 32-varying limit: use the world-position varying that is already there.
- Scripts tween it (`wpe.set_dissolve`). Use cases: deaths, spawning, teleports.
- Needs: scene key, inspector, script API, docs, `api_tour.luau`, and a golden test.

## Ideas for later
From [Eteru-ThreeJS-VFX](https://github.com/SunneV/Eteru-ThreeJS-VFX), which only gave us the ideas; we'd write our own:
- **Shockwaves:** an expanding ground ring plus a ripple across the screen, reusing the heat haze and slash distortion.
- **Effect sequences:** a timeline asset with named phases that fires particles, slashes, trails, sounds, shakes and flashes from a seed. One call plays the whole effect.
- **Cel-shaded looks:** cel bands (flat shading steps), ink outlines (from depth and normal edges) over a glow, and a "stepped" option that updates effects at 15 fps.
- **Ground debris:** particles that collide with and bounce off the ground plane.
