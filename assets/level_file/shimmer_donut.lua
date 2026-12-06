-- ============================================================
-- shimmer donut: the very first pixelated donut next to the current one, to compare them.
-- The default level. The web build cannot run the compute shaders, so it draws everything here
-- from files saved on desktop (assets/baked). After changing a shape setting, re-save on desktop
-- once the grass has finished baking:
--   cloud_bake_save()   grass_bake_save()   shimmer_donut_bake_save()
--
--   left  (x 0):  the current donut. Probe cameras turn it into squares fixed in the world; where a
--                 square is and what colour it has do not depend on your camera.
--   right (x 24): the first version (non_entitys/shimmer_donut.c). The spheres are sampled on a
--                 grid fixed to the screen, pixel_size screen pixels per cell, and every fragment
--                 picks its ramp colour from its own light. Move the camera and its pixels change.
--
-- Both are the same donut: same radius, thickness, tilt, noise and ramp. Both stand on the same
-- kind of grass (baked squares); only the donut differs.
--   shimmer_donut(false)                              hide the first version
--   shimmer_donut_param("pixel_size", 10)             chunkier grid
--   shimmer_donut_param("ramp_per_fragment", false)   screen grid, but one colour per splat
--   shimmer_donut_param("dither", 0.6)                checker the ramp colours at the bands
-- every cloud_param name works with shimmer_donut_param.
-- ============================================================

-- the current donut (the settings of donut.lua, without the grass)
cloud_box(0, 7, 0, 10, 6.5, 10)
cloud_param("shape", 1)
cloud_param("donut_radius", 6)
cloud_param("donut_thickness", 2.2)
cloud_param("donut_tilt", 25)
cloud_param("cell_size", 0.3)
cloud_param("noise_amount", 0.6)
cloud_param("wind_x", 0.25)
cloud_param("pixelate", true)
cloud_param("pixel_mode", 3)
cloud_param("probes", 14)
cloud_param("probe_snap", true)
cloud_param("pixel_scale", 1.75)
cloud_param("pixel_world", 0.25)
cloud_ramp(84, 94, 122, 125, 135, 161, 171, 179, 196, 214, 219, 230, 250, 250, 250)
cloud_baked("assets/baked/donut_cloud.quads") -- the same donut as donut.lua, so the same file
cloud(true)

-- grass under the current donut: the settings of donut.lua
grass_box(0, 2.0, 0, 14, 2.1, 14)
grass_param("shape", 2)
grass_param("tuft_spacing", 1.7)
grass_param("tuft_height", 4.0)
grass_param("tuft_blades", 4)
grass_param("blade_radius", 0.05)
grass_param("tuft_spread", 0.3)
grass_param("cell_size", 0.1)
grass_param("radius", 0.6)
grass_param("shell_only", false)
grass_param("noise_amount", 0.25)
grass_param("noise_frequency", 0.15)
grass_param("wind_x", 3)
grass_param("pixelate", true)
grass_param("pixel_mode", 3)
grass_param("probes", 14)
grass_param("pixel_world", 0.15)
grass_param("pixel_scale", 1.15)
grass_param("dither", 0.3)
grass_param("animate", true)
grass_ramp(28, 58, 44, 44, 92, 52, 78, 132, 60, 128, 172, 74, 186, 208, 104)
grass_baked("assets/baked/donut_grass.quads")
grass(true)

-- the first version; its settings are the defaults of shimmer_donut_reset()
shimmer_donut_baked("assets/baked/shimmer_donut.splats") -- its splats, for the web build
shimmer_donut(true)
-- the same grass, copied under it (after the grass settings above), with its own baked file
shimmer_donut_grass(true, "assets/baked/shimmer_donut_grass.quads")

volumetric_fog(false) -- the fog changes every frame, which hides what the donuts are doing
light_scheme("Studio Neutral")
-- both donuts and their grass in view, clear of the Scene panel: it opens on the right on
-- desktop and on the left in the browser
if is_web() then
  camera(-16, 30, 80, -16, 5, 0)
else
  camera(24, 24, 60, 24, 5, 0)
end
