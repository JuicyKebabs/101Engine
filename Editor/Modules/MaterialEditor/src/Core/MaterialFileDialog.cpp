#include "MaterialFileDialog.h"

#include "Engine/Core/String/StringEncoding.h"
#include "Renderer/Result.h"

#include <wrl/client.h>

#include <memory>
#include <string>

namespace MaterialFileDialog
{
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

void ReportError(HWND owner, const wchar_t* message)
{
	MessageBoxW(owner, message, L"Material Editor", MB_OK | MB_ICONERROR);
}

void ReportError(HWND owner, const rendering::Result& result)
{
	const auto message = StringEncoding::Utf8ToWide(result.message);
	ReportError(owner, message.empty() ? L"Material file operation failed." : message.c_str());
}

fs::path PickMaterialFile(
	HWND owner,
	const fs::path& folder,
	bool saving,
	COMDLG_FILTERSPEC filter,
	const wchar_t* extension,
	const wchar_t* initialName)
{
	const auto& dialogClass = saving ? __uuidof(FileSaveDialog) : __uuidof(FileOpenDialog);
	ComPtr<IFileDialog> dialog;
	FILEOPENDIALOGOPTIONS options{};

	if (FAILED(CoCreateInstance(dialogClass, nullptr, CLSCTX_INPROC_SERVER,IID_PPV_ARGS(dialog.GetAddressOf()))) ||
		FAILED(dialog->GetOptions(&options)) ||
		FAILED(dialog->SetFileTypes(1, &filter)))
	{
		ReportError(owner, L"Could not initialize the material file dialog.");
		return {};
	}

	options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;

	if (!saving)
	{
		options |= FOS_FILEMUSTEXIST;
	}
	else if (!initialName)
	{
		options |= FOS_OVERWRITEPROMPT;
	}

	if (FAILED(dialog->SetOptions(options)) ||
		(saving && FAILED(dialog->SetDefaultExtension(extension))) ||
		(initialName && FAILED(dialog->SetFileName(initialName))))
	{
		ReportError(owner, L"Could not configure the file dialog.");
		return {};
	}

	ComPtr<IShellItem> initialFolder;

	if (SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr,IID_PPV_ARGS(initialFolder.GetAddressOf()))))
	{
		dialog->SetFolder(initialFolder.Get());
	}

	const HRESULT shown = dialog->Show(owner);

	if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED))
	{
		return {};
	}

	ComPtr<IShellItem> item;
	PWSTR fileName = nullptr;

	if (FAILED(shown) || FAILED(dialog->GetResult(item.GetAddressOf())) ||
		FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &fileName)))
	{
		ReportError(owner, L"Could not get the selected material path.");
		return {};
	}

	const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> selected(fileName, CoTaskMemFree);
	const fs::path path(selected.get());
	const std::wstring expectedExtension = std::wstring(L".") + extension;

	if (CompareStringOrdinal(path.extension().c_str(), -1, expectedExtension.c_str(), -1, TRUE) != CSTR_EQUAL)
	{
		ReportError(owner, L"The selected file has the wrong extension.");
		return {};
	}

	return path;
}

}
