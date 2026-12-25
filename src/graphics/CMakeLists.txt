add_library(wpe_graphics STATIC
    afterimages.c
    animation.c
    billboard.c
    color_grade.c
    components.c
    debug_lines.c
    draw2d.c
    env_zone.c
    material_shader.c
    particles.c
    postfx.c
    scene_render.c
    sky.c
    slash.c
    anim_states.c
    trail.c
    marks.c
    flame.c
    bulge.c
    lightning.c
    rope.c
    cloth.c
    spring_bone.c
    transition.c
    water.c)
add_library(wpe::graphics ALIAS wpe_graphics)

target_link_libraries(wpe_graphics PUBLIC wpe::core wpe::math wpe::ecs wpe::scene wpe::renderer wpe::assets)
wpe_configure_target(wpe_graphics)

# Shaders run per vertex/pixel; keep them optimized in Debug builds as well.
if(NOT MSVC)
    set_source_files_properties(material_shader.c billboard.c color_grade.c draw2d.c postfx.c sky.c PROPERTIES COMPILE_OPTIONS "-O2")
endif()
