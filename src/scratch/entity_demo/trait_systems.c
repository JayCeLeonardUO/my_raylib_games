// The trait systems of entity_demo: loops over the entities that act on them according to their
// traits. Each is one function, system_<verb>_<what>(ctx), in its own file under trait_systems/.
// It takes only the game context, constrained by a concept (<What>Ctx) that lists everything the
// system needs from it.
//
// This is the only file main.cpp includes for them: add a new system by adding its #include here.
// Unity-build style: included once inside namespace GameCtxAPI, just above update.c, so a system
// sees Entity, EntityList, the trait macros and the draw helpers. C++ despite the extension; not
// compiled on its own.

#include "trait_systems/point_shadows.c" // system_collect_point_shadows(ctx), system_capture_point_shadows(ctx)
#include "trait_systems/base_models.c" // system_draw_base_models(ctx)
#include "trait_systems/billboards.c" // system_draw_billboards(ctx)
#include "trait_systems/bloom_sources.c" // system_draw_bloom_sources(ctx)
#include "trait_systems/animations.c" // system_draw_animations(ctx)
#include "trait_systems/text_labels.c" // system_draw_text_labels(ctx)
#include "trait_systems/hover_card.c" // system_draw_hover_card(ctx)
