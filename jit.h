#pragma once
#include <array>
#include <cstdint>
#include <vector>

// Finding and patching 4-byte float literals inside Mono JIT-compiled methods (ported from the
// external trainer's jit_patch / damage_flinch). Each compiled method keeps its float constants in
// a small pool right after its code, read through RIP-relative movss instructions.
namespace jit
{
    // "F3 0F ?? 40" -> { 0xF3, 0x0F, -1, 0x40 }
    using Pattern = std::vector<int>;
    Pattern Parse(const char* text);

    // Every match of `pattern` within [start, start + size).
    std::vector<uintptr_t> Find(uintptr_t start, size_t size, const Pattern& pattern);

    // Resolves "movss xmm,[rip+disp32]" at match + instructionOffset to its literal's address.
    // Returns 0 unless the literal sits after the match and within maxDistance bytes of it.
    uintptr_t RipLiteral(uintptr_t match, uint32_t instructionOffset, uint32_t disp32Offset,
                         uint32_t instructionLength, uintptr_t maxDistance);

    using Bytes4 = std::array<uint8_t, 4>;

    // One literal we switch between the game's value and ours.
    struct LiteralPatch
    {
        uintptr_t address = 0;
        Bytes4    normal{};     // the game's value
        Bytes4    patched{};    // ours
        bool      applied = false;

        // Sets up the patch if the literal currently holds `normal` (or `patched`, left over from
        // an earlier session that didn't unload cleanly). Anything else = unknown build: refuses.
        bool Init(uintptr_t literal, const Bytes4& normalValue, const Bytes4& patchedValue);

        bool Apply();    // writes `patched` if the literal still holds `normal`
        bool Revert();   // writes `normal` back if the literal still holds `patched`; true if it did
    };
}
