---
paths:
  - "src/physics/**"
  - "tests/unit/physics/**"
  - "tests/stress/test_stress_physics.c"
---

# Physics

- **physics** (`physics/physics.h`, Box3D private): one `WPE_Physics` per world registers `WPE_COMP_PHYSICS_RIGIDBODY`/`COLLIDER`; destroy it before the world.
  - Bodies and shapes are created lazily in `wpe_physics_step` (or immediately by `wpe_physics_refresh`). Component settings and world scale are read only at creation, so call refresh after changing them.
  - A body is matched to its entity through `body_entities[b3BodyId.index1]`, not Box3D `userData` (clang-tidy rejects integer-to-pointer casts, and the codebase uses no NOLINT).
  - Teleport detection compares the entity's world pose with the body using a distance-scaled tolerance, so the float error of the parent-relative write-back never registers as a move.
  - Box3D's allocator and assert hooks are process-global and are installed once. Its triangle meshes are referenced, not copied, so each mesh collider owns its `b3MeshData` (hulls are copied by Box3D).
  - The solver is single-threaded (Box3D's task callbacks need asynchronous tasks, which `wpe_jobs` lacks).
  - Queries (`wpe_physics_raycast`, `_shape_cast`, `_overlap`) take a `WPE_QueryFilter` (NULL: solid colliders). Box3D's queries return sensors too, so every callback goes through `wpe__query_accepts`. Mesh shapes have sensor events off: Box3D's sensor overlap has no proxy for a mesh visitor (`b3MakeShapeProxy` asserts).
  - Character controllers (`WPE_CharacterController`, component 20) get a kinematic capsule body and move with `wpe_character_move` (Box3D's mover: collide → solve planes → cast). See AGENTS.md §4.3.1 for the rules added on top (steep-slope walls, ground holding and snapping, soft dynamic bodies, steps, teleports). Its body follows walks with velocity but jumps to positions set by game code (`wpe__moved_to` tells them apart), or a respawn would drag it through every trigger on the way. The capsule is always upright and ignores the entity's scale.
  - `wpe_physics_sync` brings bodies in line with an edited world without stepping: it creates pending bodies, places them at their entities' poses and rebuilds shapes whose world scale changed (`WPE_Collider.wpe__scale`). The editor calls it every edit-mode frame. Never call it between steps of a running simulation.
