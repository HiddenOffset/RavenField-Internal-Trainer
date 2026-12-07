#include "pch.h"
#include "jit.h"
#include "mem.h"
#include <cstdlib>
#include <cstring>

namespace
{
    bool ReadBytes4(uintptr_t address, jit::Bytes4& out)
    {
        return mem::SafeCopy(out.data(), reinterpret_cast<const void*>(address), out.size());
    }

    // JIT pages are normally already RWX; VirtualProtect covers the case where they aren't.
    bool WriteBytes4(uintptr_t address, const jit::Bytes4& bytes)
    {
        void* target = reinterpret_cast<void*>(address);
        DWORD oldProtect = 0;
        if (!VirtualProtect(target, bytes.size(), PAGE_EXECUTE_READWRITE, &oldProtect))
            return false;

        const bool ok = mem::SafeCopy(target, bytes.data(), bytes.size());
        VirtualProtect(target, bytes.size(), oldProtect, &oldProtect);
        FlushInstructionCache(GetCurrentProcess(), target, bytes.size());
        return ok;
    }
}

namespace jit
{
    Pattern Parse(const char* text)
    {
        Pattern pattern;
        while (*text)
        {
            if (*text == ' ') { ++text; continue; }
            if (*text == '?')
            {
                pattern.push_back(-1);
                text += (text[1] == '?') ? 2 : 1;
                continue;
            }
            const char hex[3] = { text[0], text[1], '\0' };
            pattern.push_back(static_cast<int>(strtoul(hex, nullptr, 16)));
            text += 2;
        }
        return pattern;
    }

    std::vector<uintptr_t> Find(uintptr_t start, size_t size, const Pattern& pattern)
    {
        std::vector<uintptr_t> matches;
        if (!start || pattern.empty() || size < pattern.size())
            return matches;

        std::vector<uint8_t> code(size);
        if (!mem::SafeCopy(code.data(), reinterpret_cast<const void*>(start), size))
            return matches;

        for (size_t i = 0; i + pattern.size() <= size; ++i)
        {
            bool match = true;
            for (size_t j = 0; j < pattern.size() && match; ++j)
                match = pattern[j] < 0 || code[i + j] == static_cast<uint8_t>(pattern[j]);
            if (match)
                matches.push_back(start + i);
        }
        return matches;
    }

    uintptr_t RipLiteral(uintptr_t match, uint32_t instructionOffset, uint32_t disp32Offset,
                         uint32_t instructionLength, uintptr_t maxDistance)
    {
        const uintptr_t instruction = match + instructionOffset;
        int32_t disp32 = 0;
        if (!mem::SafeRead(instruction + disp32Offset, disp32))
            return 0;

        // RIP-relative addressing counts from the next instruction.
        const uintptr_t literal = instruction + instructionLength + static_cast<intptr_t>(disp32);
        if (literal <= match || literal - match > maxDistance)
            return 0;
        return literal;
    }

    bool LiteralPatch::Init(uintptr_t literal, const Bytes4& normalValue, const Bytes4& patchedValue)
    {
        address = 0;
        applied = false;

        Bytes4 current{};
        if (!literal || !ReadBytes4(literal, current))
            return false;
        if (current != normalValue && current != patchedValue)
            return false;

        address = literal;
        normal = normalValue;
        patched = patchedValue;

        // Left patched by an earlier session: put the game's value back first.
        if (current == patchedValue)
            WriteBytes4(address, normal);
        return true;
    }

    bool LiteralPatch::Apply()
    {
        if (!address) return false;
        if (applied) return true;

        Bytes4 current{};
        if (!ReadBytes4(address, current) || current != normal || !WriteBytes4(address, patched))
            return false;
        applied = true;
        return true;
    }

    bool LiteralPatch::Revert()
    {
        if (!address || !applied) return false;

        Bytes4 current{};
        const bool reverted = ReadBytes4(address, current) && current == patched && WriteBytes4(address, normal);
        applied = false;
        return reverted;
    }
}
