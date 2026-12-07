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

	bool SafeCopy(void* dst, const void* src, size_t size)
	{
		__try
		{
			memcpy(dst, src, size);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	// 1. A pure C-style helper function to handle the dangerous memory reading.
	// Because it only uses plain pointers and integers, it doesn't require C++ unwinding, avoiding C2712.
	static uintptr_t findDMAAddy_Safe(uintptr_t ptr, const unsigned int* offsets, size_t size)
	{
		uintptr_t addr = ptr;
		__try 
		{
			for (size_t i = 0; i < size; ++i)
			{
				if (!addr) return 0;
				addr = *(uintptr_t*)addr;
				if (!addr) return 0;
				addr += offsets[i];
			}
			return addr;
		}
		__except (EXCEPTION_EXECUTE_HANDLER) 
		{
			return 0; // Caught a bad read, fail safely
		}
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
		// Pass the raw data of the vector to the safe C-style helper
		return findDMAAddy_Safe(ptr, offsets.data(), offsets.size());
	}
}



