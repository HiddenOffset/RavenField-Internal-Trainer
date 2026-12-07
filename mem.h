#pragma once
#include <windows.h>
#include <cstdint>

// Guarded memory access: a bad address returns false instead of crashing the game.
namespace mem
{
	bool SafeCopy(void* dst, const void* src, size_t size);

	template <typename T>
	bool SafeRead(uintptr_t address, T& out)
	{
		return address != 0 && SafeCopy(&out, reinterpret_cast<const void*>(address), sizeof(T));
	}

	template <typename T>
	bool SafeWrite(uintptr_t address, const T& value)
	{
		return address != 0 && SafeCopy(reinterpret_cast<void*>(address), &value, sizeof(T));
	}
}
