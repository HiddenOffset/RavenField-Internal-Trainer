#include "pch.h"
#include "gui.h"
#include "imgui.h"

void RenderGui(GameState& state)
{
    if (state.menuOpen)
    {
        ImGui::Begin("1.0 by hiddenOffset", &state.menuOpen, ImGuiWindowFlags_AlwaysAutoResize);

        ImGui::Text("Press INSERT to toggle menu");
        ImGui::Separator();

        ImGui::Checkbox("Infinite Health [numpad 1]", &state.health.enabled);
        ImGui::Checkbox("Infinite Ammo [numpad 2]", &state.ammo.enabled);
        ImGui::Checkbox("Spread [numpad 3]", &state.spread.enabled);
        ImGui::Checkbox("No Overheat [numpad 4]", &state.overheat.enabled);
        ImGui::Checkbox("No Fall [numpad 5]", &state.noFall.enabled);

        ImGui::Text("Player Speed Multiplier");
        ImGui::SliderFloat("##speedslider", &state.speedMulti, 1.0f, 10.0f);

        ImGui::Separator();
        ImGui::TextColored(ImVec4(1, 0, 0, 1), "Press END to Eject");

        ImGui::End();
    }
}