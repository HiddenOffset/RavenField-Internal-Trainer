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
}