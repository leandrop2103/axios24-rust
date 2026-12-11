#pragma once
#include "imgui.h"
#include "model.hpp"

namespace axios24::ui {

void apply_axios_theme(bool dark_theme);
void render_app(Axios24State& state, ImTextureID ferris_logo_tex);

} // namespace axios24::ui

namespace axios24 {
int run_all_tests();
} // namespace axios24
