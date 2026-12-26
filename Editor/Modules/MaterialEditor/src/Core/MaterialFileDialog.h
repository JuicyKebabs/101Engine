#pragma once

#include <Windows.h>
#include <shobjidl.h>

#include <filesystem>

namespace rendering { struct Result; }

namespace MaterialFileDialog
{
	void ReportError(HWND owner, const wchar_t* message);
	void ReportError(HWND owner, const rendering::Result& result);

	std::filesystem::path PickMaterialFile(
		HWND owner,
		const std::filesystem::path& folder,
		bool saving,
		COMDLG_FILTERSPEC filter = { L"Material (*.material)", L"*.material" },
		const wchar_t* extension = L"material",
		const wchar_t* initialName = nullptr);
}
