#include "pch.h"
#include "gui.h"
#include "config.h"
#include "game.h"
#include "tick.h"
#include "imgui.h"
#include <cstdio>

namespace
{
    // Checkbox bound to an atomic setting; saves trainer.ini when clicked.
    void Toggle(const char* label, std::atomic<bool>& setting)
    {
        bool value = setting;
        if (ImGui::Checkbox(label, &value))
        {
            setting = value;
            settings::Save();
        }
    }

    void StatusSection()
    {
        const game::SchemaStatus& s = game::Status();
        if (!s.monoReady)
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Mono: not ready (see log)");
        else
            ImGui::Text("Classes %d/%d, EA40 offsets %d/%d, fields by name: %s",
                        s.classesFound, s.classesExpected, s.offsetsMatched, s.offsetsExpected,
                        game::Fields().ok ? "ok" : "MISSING");

        const tick::Snapshot t = tick::GetSnapshot();
        const bool stale = GetTickCount64() - t.tickTimeMs > 500;
        if (t.faulted)
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Tick: FAULTED (features off until re-inject)");
        else if (t.frame == 0)
            ImGui::TextDisabled("Tick: waiting (spawn in a match)");
        else
            ImGui::Text("Tick: frame %llu%s", static_cast<unsigned long long>(t.frame), stale ? " (paused)" : "");

        if (t.hasPlayer && !stale)
            ImGui::Text("Health: %.0f / %.0f%s", t.playerHealth, t.playerMaxHealth, t.playerDead ? " (dead)" : "");
    }
}

void RenderGui(GameState& state)
{
    if (!state.menuOpen)
        return;

    char title[64];
    snprintf(title, sizeof(title), "RavenField Internal %s by hiddenOffset", config::kVersion);

    bool open = true;
    ImGui::Begin(title, &open, ImGuiWindowFlags_AlwaysAutoResize);
    if (!open)
        state.menuOpen = false;

    ImGui::SeparatorText("Player");
    Toggle("God mode", state.godMode);
    Toggle("No fall", state.noFall);
    Toggle("Ignore player (bots ignore you)", state.ignorePlayer);
    Toggle("No damage flinch", state.noDamageFlinch);

    float speed = state.speed;
    if (ImGui::SliderFloat("Speed", &speed, 1.0f, 10.0f, "%.1fx"))
        state.speed = speed;
    if (ImGui::IsItemDeactivatedAfterEdit())
        settings::Save();

    ImGui::SeparatorText("Weapon");
    Toggle("Infinite ammo", state.infiniteAmmo);
    Toggle("Infinite reserve", state.infiniteReserve);
    Toggle("No spread buildup", state.noSpread);
    Toggle("No overheat", state.noOverheat);
    Toggle("No recoil", state.noRecoil);
    Toggle("No weapon bob (+ centered aim)", state.noBob);

    ImGui::SeparatorText("Aim / Visual");
    Toggle("Bot dot ESP", state.esp);
    Toggle("Visible targets only (green = visible)", state.visibleOnly);
    Toggle("Aim assist (hold Left Alt)", state.aimAssist);

    ImGui::Separator();
    if (ImGui::CollapsingHeader("Status"))
        StatusSection();

    ImGui::TextDisabled("INSERT menu   END unload");

    ImGui::End();
}
