#include "pch.h"
#include "mem.h"
#include <cstring>

namespace mem
{
	// No C++ objects here, so SEH is allowed: an access violation is caught and reported as false.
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
}
