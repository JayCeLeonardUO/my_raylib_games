// Trait system: draws a card at the mouse for the hovered entity when it is a HOVER_CARD entity:
// its name and its log_text. A trait that also reads entity data (log_text), not just a bit. It
// draws in 2D, straight onto the finished frame: update() calls it last, after the sun glints.
//   HOVER_CARD   selects the entity; of those, only the one under the mouse gets a card
// Reads: the hovered entity's model name, _debug_name and log_text (draw_hover_card() in
// main.cpp), ctx.frame_buffer for which entity is hovered and where the mouse is, and
// ctx.highlight_color for the card. Writes nothing.
//
// Unity-build style: included once, through trait_systems.c, inside namespace GameCtxAPI in
// main.cpp. It is C++ despite the extension and is not compiled on its own.

/// Everything system_draw_hover_card() needs from the game context. A context missing one of
/// these, or holding it as another type, fails to compile at the call.
template <typename T>
concept HoverCardCtx =
    std::same_as<decltype(T::entities), EntityList> &&      // the hovered entity is looked up here
    std::same_as<decltype(T::frame_buffer), FrameBuffer> && // this frame's hovered ref and mouse
    std::same_as<decltype(T::highlight_color), Color>;      // the card's border and heading

/**
 * @brief Draw the hover card of the hovered entity if it has HOVER_CARD. Call in 2D, after
 *        RenderAPI::rasterize(), once mouse picking has filled the current frame.
 */
inline void system_draw_hover_card(HoverCardCtx auto& ctx) {
  auto& frame = ctx.frame_buffer.current();
  DECLARE_TRAIT(HOVER_CARD, "shows this entity's log_text in a card at the mouse while hovered");
  if (auto& h = ctx.entities[get_hovered(ctx.frame_buffer)]) {
    if (HAS_TRAIT(h, HOVER_CARD))
      draw_hover_card(h, frame.mouse, ctx.highlight_color);
  }
}
