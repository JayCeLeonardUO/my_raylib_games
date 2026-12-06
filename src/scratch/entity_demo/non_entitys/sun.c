// The sun for entity_demo: one world-space position. It draws nothing but an optional marker; it
// exists so other things can react to it (the sun glints mirror it toward the camera).
//
// It is not an entity: there is one, it lives in State as ctx.sun. A function that needs it takes
// the game context constrained by HasSun (or by a concept that includes HasSun).
//
// Unity-build style: included once, through non_entitys.c, at file scope in main.cpp. It is C++
// despite the extension and is not compiled on its own.

/// The sun. Data only.
struct sun_data {
  Vector3 pos = {40.0f, 30.0f, -25.0f}; // world space
  bool show_marker = true;              // draw a yellow sphere at pos
};

/// A game context whose member `sun` is exactly a sun_data.
template <typename T>
concept HasSun = std::same_as<decltype(T::sun), sun_data>;

/** @brief Yellow sphere at the sun, if its marker is switched on. Call inside a 3D layer. */
inline void sun_draw_marker(const HasSun auto& ctx) {
  if (ctx.sun.show_marker)
    DrawSphere(ctx.sun.pos, 1.5f, YELLOW);
}

/** @brief The sun's settings. Call inside an ImGui window. */
inline void sun_imgui(HasSun auto& ctx) {
  ImGui::DragFloat3("Sun position", &ctx.sun.pos.x, 0.5f);
  ImGui::Checkbox("Show sun", &ctx.sun.show_marker);
}
