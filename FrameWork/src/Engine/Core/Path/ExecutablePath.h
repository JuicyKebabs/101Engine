#pragma once

#include <Windows.h>
#include <filesystem>
#include <stdexcept>
#include <vector>

// The shader directory is relative to the executable, never the process working
// directory. Grow the UTF-16 buffer so installations with long/non-ASCII paths
// have the same behavior as a development build.
inline std::filesystem::path GetExecutableDirectory()
{
	std::vector<wchar_t> buffer(512);	

	// Loop until the buffer is large enough to hold the executable path
	for (;;)
	{
		// Get the full path of the module (executable) file for the current process.
		// (nullptr means the current process.)
		const DWORD copied = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));

		if (copied == 0)
		{// Failed to get the executable path, throw an exception
			throw std::runtime_error("GetModuleFileNameW failed.");
		}

		if (copied < buffer.size())
		{// Buffer has enough size to hold the executable path, return the parent directory
			return std::filesystem::path(buffer.data()).parent_path();
		}

		buffer.resize(buffer.size() * 2);	// Double the buffer size and try again
	}
}
