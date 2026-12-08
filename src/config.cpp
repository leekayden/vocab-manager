#include "config.h"

#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>

static std::wstring ConfigFilePath() {
	wchar_t appData[MAX_PATH] = {};
	if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, appData))) {
		std::wstring dir = std::wstring(appData) + L"\\VocabManager";
		SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
		return dir + L"\\config.ini";
	}
	return L"config.ini";
}

AppConfig LoadConfig() {
	AppConfig config;
	wchar_t buf[2048] = {};
	const std::wstring path = ConfigFilePath();

	GetPrivateProfileStringW(L"connection", L"server", L"", buf, 2048, path.c_str());
	config.serverUrl = buf;
	GetPrivateProfileStringW(L"connection", L"apikey", L"", buf, 2048, path.c_str());
	config.apiKey = buf;

	// Trim stray whitespace/quotes that editors sometimes add.
	auto trim = [](std::wstring& s) {
		const wchar_t* ws = L" \t\r\n\"";
		size_t b = s.find_first_not_of(ws);
		size_t e = s.find_last_not_of(ws);
		s = (b == std::wstring::npos) ? L"" : s.substr(b, e - b + 1);
	};
	trim(config.serverUrl);
	trim(config.apiKey);
	while (!config.serverUrl.empty() && config.serverUrl.back() == L'/')
		config.serverUrl.pop_back();
	return config;
}

void SaveConfig(const AppConfig& config) {
	const std::wstring path = ConfigFilePath();
	WritePrivateProfileStringW(L"connection", L"server", config.serverUrl.c_str(), path.c_str());
	WritePrivateProfileStringW(L"connection", L"apikey", config.apiKey.c_str(), path.c_str());
}
