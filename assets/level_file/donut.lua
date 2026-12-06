-- ============================================================
-- splat cloud scene, donut version: the same splatted cloud as desktop_only/cloud.lua, but the SDF is a
-- torus lying flat instead of the blobs. The noise still eats at it, so it stays cloudy.
--   cloud_param("donut_radius", 7)      ring radius
--   cloud_param("donut_thickness", 3)   tube radius
--   cloud_param("noise_amount", 0)      a clean donut
--   cloud_param("donut_spin", 30)       make it turn (degrees per second)
--   cloud_param("donut_tilt", 0)        lay it flat; a flat donut turning shows only its lumps moving
-- keep the donut inside the box set by cloud_box, or the edge gets cut off: sideways it needs
-- radius + thickness, and a tilted one needs more height.
-- ============================================================

cloud_box(0, 7, 0, 10, 6.5, 10) -- centre, half extent (tall enough for the tilted donut)
cloud_param("shape", 1)       -- 0 blobs, 1 donut
cloud_param("donut_radius", 6)
cloud_param("donut_thickness", 2.2)
cloud_param("donut_tilt", 25)  -- leaning over, so the turning is visible
cloud_param("donut_spin", 0)   -- degrees per second about the vertical axis. Off: the probes and the
                               -- square lattice are fixed in the world, so a turning donut is re-sampled
                               -- every frame and its squares change, the same as if the camera trick was not there
cloud_param("cell_size", 0.3)
cloud_param("noise_amount", 0.6)
cloud_param("wind_x", 0.25)

-- pixelated: 14 probe cameras surround the cloud. Every texel a probe sees becomes one square
-- in the world, pixel_world units wide and coloured from the ramp (dark to light, 0-255), until
-- the cloud is covered from every side. Where a square is and what colour it has do not depend
-- on your camera, so moving the camera cannot make them shimmer.
--   cloud_param("pixelate", false)   back to the smooth spheres
--   cloud_param("pixel_world", 0.4)  chunkier
--   cloud_param("probes", 6)         fewer cameras: cheaper, but holes on slanted parts
--   cloud_param("pixel_scale", 1.2)  smaller squares; dark slits appear where deeper squares show through
--   cloud_param("dither", 0.6)       checker the ramp colours into each other at the bands
--   cloud_param("shade_smooth", 3)   broader, calmer colour bands (1 = more detail)
--   cloud_param("pixel_mode", 2)     the earlier version: one sprite whose grid is pinned to the cloud
-- animation (off here): cloud_param("animate", true) and/or cloud_param("donut_spin", 1). The loop is
-- baked once into a sprite sheet of quads and played back by choosing a slice of it, so nothing is
-- re-sampled while it plays. The spin makes one turn per loop; the wind goes round in a circle so it loops.
--   cloud_param("sheet_frames", 24)  frames in the loop
--   cloud_param("sheet_fps", 12)     playback rate; a loop lasts sheet_frames / sheet_fps seconds
--   cloud_param("sheet_hold", 5)     show one frame (-1 plays)
--   cloud_param("sheet", false)      no sheet: re-sample every frame, with the straight non-looping wind
cloud_param("pixelate", true)
cloud_param("pixel_mode", 3)
cloud_param("probes", 14)
cloud_param("probe_snap", true)  -- squares sit on one world lattice; false = each probe's own grid
cloud_param("pixel_scale", 1.75) -- big enough that no gaps show between lattice squares at a slant
cloud_param("pixel_world", 0.25)
cloud_ramp(84, 94, 122, 125, 135, 161, 171, 179, 196, 214, 219, 230, 250, 250, 250)

-- The web build cannot bake (no compute shaders in WebGL 2); it draws the quads saved in this
-- file. After changing any shape setting above, re-save on desktop once the picture has settled:
--   cloud_bake_save()   and   grass_bake_save()
-- cloud_param("use_baked", true) shows on desktop exactly what the web will show.
cloud_baked("assets/baked/donut_cloud.quads")
cloud(true)

-- For comparison with the very first pixelated donut, the one that shimmers when the camera
-- moves: load_level("shimmer_donut.lua") shows both side by side.

-- grass: long tufts under the donut. The same pipeline as the cloud (SDF in the compute shader ->
-- splats -> probe cameras -> baked squares), run by a second system with shape 2; every cloud_param
-- name works with grass_param. The sway is driven by brownian noise sampled at each tuft's root:
--   noise_amount     how far the gusts bend the blades (fraction of their height)
--   noise_frequency  size of the gusts (smaller = broader waves across the patch)
--   wind_x / wind_z  the way the gusts push and how fast they flow
-- With animate on, the sway is baked into a looping sprite sheet of quads, like the cloud's.
--   grass_param("animate", false)   still grass: one bake
grass_box(0, 2.0, 0, 14, 2.1, 14) -- bottom face = the ground (y -0.1); tufts fill a circle inside it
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

light_scheme("Studio Neutral")
camera(12, 19, 30, 6, 4.5, -3) -- from above so the hole shows; aimed right of it, clear of the Scene panel
