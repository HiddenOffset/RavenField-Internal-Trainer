#include "pch.h"
#include "mem.h"

namespace mem
{
	//external versions of patching functions that take a process handle as an argument
	void PatchEx(BYTE* dst, BYTE* src, unsigned int size, HANDLE hProcess)
	{
		DWORD oldProtect;
		VirtualProtectEx(hProcess, dst, size, PAGE_EXECUTE_READWRITE, &oldProtect);
		WriteProcessMemory(hProcess, dst, src, size, nullptr);
		VirtualProtectEx(hProcess, dst, size, oldProtect, &oldProtect);
	}
	void NopEx(BYTE* dst, unsigned int size, HANDLE hProcess)
	{
		BYTE* nopArray = new BYTE[size];
		memset(nopArray, 0x90, size);

		PatchEx(dst, nopArray, size, hProcess);
		delete[] nopArray;
	}
	uintptr_t findDMAAddy(HANDLE hProc, uintptr_t ptr, std::vector<unsigned int> offsets)
	{
		uintptr_t addr = ptr;
		for (unsigned int i = 0; i < offsets.size(); ++i)
		{
			ReadProcessMemory(hProc, (BYTE*)addr, &addr, sizeof(addr), 0);
			addr += offsets[i];
		}
		return addr;
	}

	//internal versions of patching functions that operate on the current process
	void mem::Patch(BYTE* dst, BYTE* src, unsigned int size)
	{
		DWORD oldProtect;
		VirtualProtect(dst, size, PAGE_EXECUTE_READWRITE, &oldProtect);
		memcpy(dst, src, size); // Direct memory copy instead of WriteProcessMemory
		VirtualProtect(dst, size, oldProtect, &oldProtect);
	}

	void mem::Nop(BYTE* dst, unsigned int size)
	{
		BYTE* nopArray = new BYTE[size];
		memset(nopArray, 0x90, size);

		Patch(dst, nopArray, size);
		delete[] nopArray;
	}

	uintptr_t mem::findDMAAddy(uintptr_t ptr, std::vector<unsigned int> offsets)
	{
		uintptr_t addr = ptr;
		for (unsigned int i = 0; i < offsets.size(); ++i)
		{
			// Safely check if we can read the memory before moving forward.
			if (IsBadReadPtr((void*)addr, sizeof(uintptr_t)))
				return 0;

			addr = *(uintptr_t*)addr; // Dereference safely
			
			if (addr == 0) // If the pointer is fundamentally null, abort
				return 0;

			addr += offsets[i];
		}
		return addr;
	}
}


