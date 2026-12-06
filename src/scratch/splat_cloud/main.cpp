/**
 * @file main.cpp
 * @brief Splatted cloud proof of concept: a grey cloud drawn as instanced spheres.
 *
 * The cloud itself is src/mylibs/splat_cloud.hpp (compute-shader SDF -> splat buffer -> one
 * instanced sphere draw); this is just a window, an orbit camera and its settings panel.
 * The same cloud is available in entity_demo through assets/level_file/desktop_only/cloud.lua.
 *
 * Desktop only: needs GL 4.3 for compute shaders. Run from the project root so assets/ resolves.
 *
 * Controls: right mouse drag orbits, wheel zooms.
 * Set SPLAT_CLOUD_SHOT=<file.png> to save a screenshot after a second and exit.
 */

#include "../../mylibs/splat_cloud.hpp"

#include "rlImGui.h"

#include <cstdlib>

int main() {
  SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE);
  InitWindow(1280, 720, "Splat Cloud");
  SetTargetFPS(60);
  rlImGuiSetup(true);

  SplatCloud::System cloud;
  cloud.p.enabled = true;

  // orbit camera
  float yaw = 0.6f, pitch = 0.12f, dist = 34.0f;
  Camera3D cam = {0};
  cam.up = {0.0f, 1.0f, 0.0f};
  cam.fovy = 45.0f;
  cam.projection = CAMERA_PERSPECTIVE;

  const char* shot_path = std::getenv("SPLAT_CLOUD_SHOT");
  int frame = 0;

  while (!WindowShouldClose()) {
    if (!ImGui::GetIO().WantCaptureMouse) {
      if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        Vector2 d = GetMouseDelta();
        yaw -= d.x * 0.005f;
        pitch = Clamp(pitch + d.y * 0.005f, -1.4f, 1.4f);
      }
      dist = Clamp(dist * (1.0f - GetMouseWheelMove() * 0.1f), 3.0f, 120.0f);
    }
    cam.target = cloud.p.center;
    cam.position = Vector3Add(cam.target, {dist * std::cos(pitch) * std::sin(yaw), dist * std::sin(pitch),
                                           dist * std::cos(pitch) * std::cos(yaw)});

    cloud.compute(GetFrameTime(), cam);

    BeginDrawing();
    ClearBackground({92, 128, 170, 255});
    BeginMode3D(cam);
    DrawGrid(40, 1.0f);
    cloud.draw();
    EndMode3D();

    rlImGuiBegin();
    ImGui::SetNextWindowPos({16, 16}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Splat Cloud")) {
      ImGui::Text("FPS %d", GetFPS());
      cloud.draw_imgui();
    }
    ImGui::End();
    rlImGuiEnd();
    EndDrawing();

    if (shot_path && ++frame == 60) {
      Image img = LoadImageFromScreen();
      ExportImage(img, shot_path);
      UnloadImage(img);
      break;
    }
  }

  cloud.unload();
  rlImGuiShutdown();
  CloseWindow();
  return 0;
}
