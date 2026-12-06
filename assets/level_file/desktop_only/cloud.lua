-- ============================================================
-- splat cloud scene: one grey cloud over the empty ground.
-- the cloud is src/mylibs/splat_cloud.hpp: a compute shader runs an SDF over a grid and
-- one instanced call draws a sphere per cell inside it. Desktop only (GL 4.3 compute).
-- tweak it live in the Scene panel under "Splat Cloud", or from the console:
--   cloud_param()                  lists the settings
--   cloud_param("seed", 7)         a different cloud
--   cloud_param("normal_blend", 0) see the individual spheres
-- ============================================================

cloud_box(0, 6, 0, 13, 5, 8) -- centre, half extent
cloud_param("seed", 4)
cloud_param("blobs", 9)
cloud_param("cell_size", 0.3)
cloud_param("noise_amount", 0.9)
cloud_param("wind_x", 0.25)
cloud(true)

light_scheme("Studio Neutral")
camera(16, 8, 34, 7, 5.5, -4) -- aimed right of the cloud so the Scene panel does not cover it
