#include "pch.h"
#include "gui.h"
#include "config.h"
#include "game.h"
#include "imgui.h"
#include <cstdio>

void RenderGui(GameState& state)
{
    if (!state.menuOpen)
        return;

    char title[64];
    snprintf(title, sizeof(title), "RavenField Internal %s by hiddenOffset", config::kVersion);

    ImGui::Begin(title, &state.menuOpen, ImGuiWindowFlags_AlwaysAutoResize);

    ImGui::TextUnformatted("Injected and hooked (Phase 2: Mono bridge).");
    ImGui::TextDisabled("No features are active yet. They return in Phase 4.");
    ImGui::Separator();

    const game::SchemaStatus& s = game::Status();
    if (!s.monoReady)
    {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Mono: not ready (see log)");
    }
    else
    {
        ImGui::Text("Classes found:      %d / %d", s.classesFound, s.classesExpected);
        ImGui::Text("EA40 offsets found: %d / %d", s.offsetsMatched, s.offsetsExpected);

        const uintptr_t instance = game::ActorManagerInstance();
        if (!s.instanceFieldFound)
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "ActorManager.instance: not resolved");
        else if (instance)
            ImGui::Text("ActorManager.instance: 0x%llX", static_cast<unsigned long long>(instance));
        else
            ImGui::TextDisabled("ActorManager.instance: null (not in a match)");
    }
    ImGui::Separator();
    ImGui::TextUnformatted("INSERT  toggle this menu");
    ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "END     unload (restores everything)");

    ImGui::End();
}
