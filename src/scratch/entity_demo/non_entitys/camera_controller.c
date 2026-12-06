// The camera controller for entity_demo: the CRPG camera. WASD pans along the ground, right-drag
// orbits the target (Baldur's Gate-style). Drop-in replacement for UpdateCamera(.., CAMERA_FREE).
//
// It is not an entity: there is one, its tweakables live in State as ctx.camera_controller. It
// moves one other thing on the game context, which the CameraControllerCtx concept below names and
// the compiler checks:
//   ctx.camera  what it moves
// Reads: the tweakables, the keyboard (WASD), the mouse (right button, delta), ImGui's
// WantCaptureMouse and whether the game console is open (GameConsoleAPI::visible(), from
// src/mylibs/game_console_api.hpp: input state like the keyboard, not a field of the game context).
// Writes: ctx.camera.position and ctx.camera.target.
//
//   camera_controller_update(ctx)   each frame, from frame() in main.cpp, before update(). It does
//                                   its own gating: it returns at once while the game console is
//                                   open, so typing there does not pan the camera
//
// Unity-build style: included once, through non_entitys.c, at file scope in main.cpp. It is C++
// despite the extension and is not compiled on its own.

/// The camera controller's tweakables. Data only.
struct camera_controller_data {
  float pan_speed = 10.0f;   // world units / second
  float orbit_sens = 0.005f; // radians / pixel of mouse drag
  float pitch_min = 0.05f;   // ~3 deg above horizon
  float pitch_max = 1.45f;   // ~83 deg, near top-down
};

/// Everything the camera controller needs from the game context. A context missing one of these,
/// or holding it as another type, fails to compile at the call.
template <typename T>
concept CameraControllerCtx =
    std::same_as<decltype(T::camera_controller), camera_controller_data> && // the tweakables
    std::same_as<decltype(T::camera), Camera3D>;                            // what it moves

/** @brief Pan (WASD) and orbit (right-drag) the game camera for this frame. */
inline void camera_controller_update(CameraControllerCtx auto& ctx) {
  if (GameConsoleAPI::visible())
    return; // the console has the keyboard

  const camera_controller_data& cc = ctx.camera_controller;
  Camera3D& cam = ctx.camera;
  float dt = GetFrameTime();

  // tweakables
  const float pan_speed = cc.pan_speed;
  const float orbit_sens = cc.orbit_sens;

  //
  // WASD pan: slide camera + target together across the ground plane
  //
  Vector3 forward = Vector3Subtract(cam.target, cam.position);
  forward.y = 0.0f;
  forward = Vector3Normalize(forward);
  Vector3 right = Vector3Normalize(Vector3CrossProduct(forward, {0.0f, 1.0f, 0.0f}));

  Vector3 move = {0.0f, 0.0f, 0.0f};
  if (IsKeyDown(KEY_W))
    move = Vector3Add(move, forward);
  if (IsKeyDown(KEY_S))
    move = Vector3Subtract(move, forward);
  if (IsKeyDown(KEY_D))
    move = Vector3Add(move, right);
  if (IsKeyDown(KEY_A))
    move = Vector3Subtract(move, right);
  if (Vector3Length(move) > 0.0f) {
    move = Vector3Scale(Vector3Normalize(move), pan_speed * dt);
    cam.position = Vector3Add(cam.position, move);
    cam.target = Vector3Add(cam.target, move);
  }

  //
  // right-drag orbit: rotate camera around the target (yaw + clamped pitch)
  //
  if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) && !ImGui::GetIO().WantCaptureMouse) {
    Vector2 d = GetMouseDelta();
    Vector3 offset = Vector3Subtract(cam.position, cam.target);
    float radius = Vector3Length(offset);

    float yaw = atan2f(offset.x, offset.z) - d.x * orbit_sens;
    float pitch = asinf(offset.y / radius) - d.y * orbit_sens;

    // clamp pitch: stay above ground, below straight-down (no pole flip)
    const float pitch_min = cc.pitch_min;
    const float pitch_max = cc.pitch_max;
    if (pitch < pitch_min)
      pitch = pitch_min;
    if (pitch > pitch_max)
      pitch = pitch_max;

    offset.x = radius * cosf(pitch) * sinf(yaw);
    offset.y = radius * sinf(pitch);
    offset.z = radius * cosf(pitch) * cosf(yaw);
    cam.position = Vector3Add(cam.target, offset);
  }
}
