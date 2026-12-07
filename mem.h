#pragma once
#include <windows.h>
#include <vector>

namespace mem
{
	//external versions of patching functions that take a process handle as an argument
	void PatchEx(BYTE* dst, BYTE* src, unsigned int size, HANDLE hProcess);
	void NopEx(BYTE* dst, unsigned int size, HANDLE hProcess);
	uintptr_t findDMAAddy(HANDLE hProc, uintptr_t ptr, std::vector<unsigned int> offsets);


	//internal versions of patching functions that operate on the current process
	void Patch(BYTE* dst, BYTE* src, unsigned int size);
	void Nop(BYTE* dst, unsigned int size);
	uintptr_t findDMAAddy(uintptr_t ptr, std::vector<unsigned int> offsets);

	// Copies `size` bytes from `src`; returns false instead of crashing on a bad address.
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