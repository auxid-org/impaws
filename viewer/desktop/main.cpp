// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The desktop app: a LaVista window with the viewer in it. All of the viewer is the web app, so there is nothing else here.

#include <auxid/macros.hpp>
#include <auxid/validator.hpp>

import auxid;
import lavista;

AU_PROFILE(strict);

#if defined(_WIN32)
#include <windows.h>
#endif

using namespace au;

namespace
{
  auto run_viewer() -> Result<void>
  {
    // The build puts the web app next to the program.
    AU_TRY_VAR(program, env::executable_path());
    const auto web = program.parent_path() / "impaws-viewer-web";

    lavista::WindowOptions options;
    options.title = "Impaws viewer";
    options.spa_bundle_path = String(web.string().c_str());
    options.icon_path = String((web / "logo.png").string().c_str());
    options.width = 1200;
    options.height = 800;
    AU_TRY_VAR(window, lavista::Window::create(options));
    while (window.update())
      window.wait_for_events();
    return window.destroy();
  }

  auto start() -> int
  {
    auxid::MainThreadGuard _main_thread_guard;
    const auto result = run_viewer();
    if (result.is_err())
      auxid::get_thread_logger().error("The viewer has stopped: {}", result.unwrap_err());
    return result.is_err() ? 1 : 0;
  }
} // namespace

#if defined(_WIN32)
auto WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) -> int
{
  return start();
}
#else
auto main() -> int
{
  return start();
}
#endif
