// The non-entities of entity_demo: things there is exactly one of, that are not entities and not
// systems over entities. Each is a data struct held in State (main.cpp) plus the functions that
// work on it, in its own file under non_entitys/.
//
// This is the only file main.cpp includes for them: add a new non-entity by adding its #include
// here. Unity-build style: included once at file scope, above namespace GameCtxAPI. C++ despite
// the extension; not compiled on its own.

// shared by the fog (six cube samplers in its shader) and the point lights (one shadow cube each)
inline constexpr int MAX_POINT_LIGHTS = 6;

#include "non_entitys/three_point_lighting.c" // ThreePointLight::three_point_lighting_data -> ctx.three_point
#include "non_entitys/ground.c"               // ground_data -> ctx.ground (needs three_point_lighting.c)
#include "non_entitys/vfog.c"                 // VFog -> ctx.v_fog
#include "non_entitys/sun.c"                  // sun_data -> ctx.sun
#include "non_entitys/sun_glints.c"           // sun_glints_data -> ctx.sun_glints (needs sun.c, and
                                              // src/mylibs/triangle_particles.hpp for ctx.particles)
#include "non_entitys/camera_controller.c"    // camera_controller_data -> ctx.camera_controller
#include "non_entitys/shimmer_donut.c"        // shimmer_donut_data -> ctx.shimmer_donut (needs
                                              // src/mylibs/splat_cloud.hpp)
