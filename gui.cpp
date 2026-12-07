#include "pch.h"
#include "gui.h"
#include "config.h"
#include "imgui.h"
#include <cstdio>

void RenderGui(GameState& state)
{
    if (!state.menuOpen)
        return;

    char title[64];
    snprintf(title, sizeof(title), "RavenField Internal %s by hiddenOffset", config::kVersion);

    ImGui::Begin(title, &state.menuOpen, ImGuiWindowFlags_AlwaysAutoResize);

    ImGui::TextUnformatted("Injected and hooked (Phase 1 skeleton).");
    ImGui::TextDisabled("No features are active yet. They return in Phase 4.");
    ImGui::Separator();
    ImGui::TextUnformatted("INSERT  toggle this menu");
    ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "END     unload (restores everything)");

    ImGui::End();
}
