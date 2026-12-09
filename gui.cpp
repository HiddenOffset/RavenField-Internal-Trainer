#include "pch.h"
#include "gui.h"
#include "config.h"
#include "game.h"
#include "tick.h"
#include "silentaim.h"
#include "flop.h"
#include "tracers.h"
#include "imgui.h"
#include <cstdio>

namespace
{
    const ImVec4 kRed(1.0f, 0.35f, 0.35f, 1.0f);

    // Checkbox bound to an atomic setting; saves trainer.ini when clicked. If `unavailable` is set
    // (something it needs didn't load, e.g. after a game update), it's greyed out with the reason.
    void Toggle(const char* label, std::atomic<bool>& setting, const char* unavailable = nullptr)
    {
        if (unavailable)
        {
            ImGui::BeginDisabled();
            bool off = false;
            ImGui::Checkbox(label, &off);
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled("(unavailable)");
            ImGui::SetItemTooltip("%s", unavailable);
            return;
        }

        bool value = setting;
        if (ImGui::Checkbox(label, &value))
        {
            setting = value;
            settings::Save();
        }
    }

    // Why a group of features can't run, or nullptr if it can.
    struct Availability
    {
        const char* core = nullptr;          // every feature (fields by name + main-thread tick)
        const char* damageFlinch = nullptr;
        const char* esp = nullptr;           // ESP, visible targets only, aim assist
        const char* silentAim = nullptr;
        const char* skeleton = nullptr;
        const char* flop = nullptr;
        const char* tracers = nullptr;
        bool centeredAim = true;             // part of No weapon bob

        Availability()
        {
            if (!game::Fields().ok)
                core = "Some game fields weren't found by name (game update?). See trainer.log.";
            else if (!tick::Installed())
                core = "The main-thread hook couldn't be installed. See trainer.log.";

            damageFlinch = core ? core
                : !game::Patches().flinchFound ? "The damage thresholds weren't found in the game's code. See trainer.log."
                : nullptr;

            const game::UnityMethods& unity = game::Unity();
            esp = core ? core
                : !(unity.transformGetPosition && unity.cameraGetMain && unity.cameraWorldToScreen)
                    ? "Unity's Transform/Camera methods weren't found. See trainer.log."
                : nullptr;

            silentAim = esp ? esp
                : !game::SilentAim().found ? "Weapon.SpawnProjectile or a weapon field wasn't found. See trainer.log."
                : !silentaim::Installed() ? "The bullet hook couldn't be installed. See trainer.log."
                : silentaim::Faulted() ? "Silent aim hit an error and switched off. Re-inject to get it back."
                : nullptr;

            skeleton = esp ? esp
                : !game::Unity().transformGetParent ? "Unity's Transform.parent wasn't found. See trainer.log."
                : nullptr;

            tracers = core ? core
                : !game::Tracers().found ? "The bullet or Unity methods tracers need weren't found. See trainer.log."
                : !silentaim::Installed() ? "The bullet hook couldn't be installed. See trainer.log."
                : tracers::Faulted() ? "Tracers hit an error and switched off. Re-inject to get them back."
                : nullptr;

            flop = core ? core
                : !game::Flop().found ? "Actor.KnockOver/FallOver weren't found. See trainer.log and mono_dump.txt."
                : nullptr;

            centeredAim = game::Patches().hipPitchFound;
        }
    };

    void StatusSection()
    {
        const game::SchemaStatus& s = game::Status();
        if (!s.monoReady)
            ImGui::TextColored(kRed, "Mono: not ready (see log)");
        else
            ImGui::Text("Classes %d/%d, EA40 offsets %d/%d, fields by name: %s",
                        s.classesFound, s.classesExpected, s.offsetsMatched, s.offsetsExpected,
                        game::Fields().ok ? "ok" : "MISSING");

        const game::CodePatches& p = game::Patches();
        ImGui::Text("Code patches: damage flinch %s, centered aim %s",
                    p.flinchFound ? "ok" : "MISSING", p.hipPitchFound ? "ok" : "MISSING");

        const tick::Snapshot t = tick::GetSnapshot();
        const bool stale = GetTickCount64() - t.tickTimeMs > 500;
        if (t.faulted)
            ImGui::TextColored(kRed, "Tick: FAULTED (features off until re-inject)");
        else if (t.frame == 0)
            ImGui::TextDisabled("Tick: waiting (spawn in a match)");
        else
            ImGui::Text("Tick: frame %llu%s", static_cast<unsigned long long>(t.frame), stale ? " (paused)" : "");

        if (t.hasPlayer && !stale)
            ImGui::Text("Health: %.0f / %.0f%s", t.playerHealth, t.playerMaxHealth, t.playerDead ? " (dead)" : "");
    }

    // Flop: one press, every enemy ragdolls (pulled out of vehicles first). Only while the tick is
    // live, so a press on the main menu can't sit queued and fire at the next spawn.
    void FunSection(GameState& state, const Availability& a)
    {
        ImGui::SeparatorText("Fun");

        const tick::Snapshot t = tick::GetSnapshot();
        const bool live = t.frame != 0 && !t.faulted && GetTickCount64() - t.tickTimeMs <= 500;

        ImGui::BeginDisabled(a.flop != nullptr || !live);
        if (ImGui::Button("Flop!"))
            state.flopRequested = true;
        ImGui::EndDisabled();
        if (a.flop)
            ImGui::SetItemTooltip("%s", a.flop);
        else if (!live)
            ImGui::SetItemTooltip("Spawn in a match first.");
        else
            ImGui::SetItemTooltip("Every enemy ragdolls. Enemies in vehicles get thrown out first.");

        const flop::Result r = flop::LastResult();
        if (r.done)
        {
            ImGui::SameLine();
            if (r.failed)
                ImGui::TextDisabled("%d flopped (%d from vehicles), %d failed", r.flopped, r.unseated, r.failed);
            else
                ImGui::TextDisabled("%d flopped (%d from vehicles)", r.flopped, r.unseated);
        }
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

    const Availability a;

    if (tick::GetSnapshot().faulted)
        ImGui::TextColored(kRed, "An error stopped the features. Re-inject to get them back.");

    ImGui::SeparatorText("Player");
    Toggle("God mode", state.godMode, a.core);
    Toggle("No fall", state.noFall, a.core);
    Toggle("Ignore player (bots ignore you)", state.ignorePlayer, a.core);
    Toggle("No damage flinch", state.noDamageFlinch, a.damageFlinch);

    ImGui::BeginDisabled(a.core != nullptr);
    float speed = state.speed;
    if (ImGui::SliderFloat("Speed", &speed, 1.0f, 10.0f, "%.1fx"))
        state.speed = speed;
    if (ImGui::IsItemDeactivatedAfterEdit())
        settings::Save();
    ImGui::EndDisabled();

    ImGui::SeparatorText("Weapon");
    Toggle("Infinite ammo", state.infiniteAmmo, a.core);
    Toggle("Infinite reserve", state.infiniteReserve, a.core);
    Toggle("No spread buildup", state.noSpread, a.core);
    Toggle("No overheat", state.noOverheat, a.core);
    Toggle("No recoil", state.noRecoil, a.core);
    Toggle("No weapon bob (+ centered aim)", state.noBob, a.core);
    if (!a.core && !a.centeredAim)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("(pitch fix unavailable)");
        ImGui::SetItemTooltip("The hip-fire pitch value wasn't found in the game's code; bob and sway removal still work.");
    }

    ImGui::SeparatorText("Aim / Visual");
    Toggle("Bot dot ESP", state.esp, a.esp);
    Toggle("Skeleton ESP", state.skeleton, a.skeleton);
    Toggle("Box ESP", state.box, a.esp);
    Toggle("Bullet tracers", state.tracers, a.tracers);

    ImGui::BeginDisabled(a.tracers != nullptr);
    float tracerFade = state.tracerFade;
    if (ImGui::SliderFloat("Tracer fade", &tracerFade, 1.0f, 3.0f, "%.1f s"))
        state.tracerFade = tracerFade;
    if (ImGui::IsItemDeactivatedAfterEdit())
        settings::Save();
    ImGui::SetItemTooltip("How long a tracer takes to fade out after the bullet lands.");
    ImGui::EndDisabled();
    Toggle("Visible targets only (green = visible)", state.visibleOnly, a.esp);
    Toggle("Aim assist (hold Left Alt)", state.aimAssist, a.esp);
    Toggle("Silent aim (inside FOV circle)", state.silentAim, a.silentAim);
    Toggle("Show FOV circle", state.showFov, a.esp);

    ImGui::BeginDisabled(a.esp != nullptr);
    float fov = state.aimFov;
    if (ImGui::SliderFloat("Aim FOV", &fov, 20.0f, 600.0f, "%.0f px"))
        state.aimFov = fov;
    if (ImGui::IsItemDeactivatedAfterEdit())
        settings::Save();
    ImGui::EndDisabled();

    FunSection(state, a);

    ImGui::Separator();
    if (ImGui::CollapsingHeader("Status"))
        StatusSection();

    ImGui::TextDisabled("INSERT menu   END unload");

    ImGui::End();
}
