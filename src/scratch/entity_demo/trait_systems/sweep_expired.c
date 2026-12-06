// Trait system: counts every entity's life_time down by the frame time and removes the ones that
// have run out. It picks no trait: every entity has a life_time, so every entity is swept.
// Reads: the frame time (GetFrameTime()). Writes: e.life_time, ctx.entities (the expired ones are
// removed), ctx.selected (cleared when the selected entity is one of them).
//
//   system_sweep_expired(ctx)   first thing in update(), before picking, so nothing later in the
//                               frame sees an entity that has expired
//
// Unity-build style: included once, through trait_systems.c, inside namespace GameCtxAPI in
// main.cpp. It is C++ despite the extension and is not compiled on its own.

/// Everything system_sweep_expired() needs from the game context. A context missing one of
/// these, or holding it as another type, fails to compile at the call.
template <typename T>
concept SweepExpiredCtx =
    std::same_as<decltype(T::entities), EntityList> && // the entities to age and remove
    std::same_as<decltype(T::selected), thing_ref>;    // cleared if the selected entity expires

/**
 * @brief Age every entity by one frame and remove those whose life_time has run out.
 */
inline void system_sweep_expired(SweepExpiredCtx auto& ctx) {
  float dt = GetFrameTime();
  std::vector<thing_ref> expired;
  for (auto& e : ctx.entities) {
    e.life_time -= dt;
    if (e.life_time <= 0.0f)
      expired.push_back(e.this_ref());
  }
  for (auto& r : expired) {
    if (r == ctx.selected)
      ctx.selected = thing_ref::get_nil_ref();
    ctx.entities.remove(r);
  }
}
