#pragma once

#include <windows.h>

#include <string>

constexpr UINT WM_APP_UPDATE_RESULT = WM_APP + 2;

struct UpdateCheckResult {
	bool success = false;
	bool updateAvailable = false;
	bool silent = false;
	std::wstring latestVersion;
	std::wstring downloadUrl;
	std::wstring expectedSha256;
	std::wstring error;
};

// Runs a non-blocking GitHub Releases check on a background thread and posts
// WM_APP_UPDATE_RESULT with a heap-allocated UpdateCheckResult* as lParam.
void CheckForUpdatesAsync(HWND notifyHwnd, bool silent);

// Downloads the installer over HTTPS, verifies its SHA-256 if available,
// launches it with /SILENT, and returns true if the app should now exit.
bool DownloadAndInstallUpdate(HWND owner, const UpdateCheckResult& info);
