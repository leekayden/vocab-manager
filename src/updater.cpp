#include "updater.h"

#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "json.hpp"
#include "version.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace {

std::wstring Utf8ToWide(const std::string& s) {
	if (s.empty()) return L"";
	int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
	std::wstring out(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
	return out;
}

bool ParseSemver(const std::wstring& tag, std::array<int, 3>* out) {
	std::wstring s = tag;
	if (!s.empty() && (s[0] == L'v' || s[0] == L'V')) s.erase(s.begin());
	size_t dash = s.find(L'-');
	if (dash != std::wstring::npos) s.resize(dash);

	int parts[3] = {0, 0, 0};
	int idx = 0;
	size_t start = 0;
	while (idx < 3 && start <= s.size()) {
		size_t dot = s.find(L'.', start);
		std::wstring token = (dot == std::wstring::npos) ? s.substr(start) : s.substr(start, dot - start);
		if (token.empty()) return false;
		for (wchar_t c : token) {
			if (c < L'0' || c > L'9') return false;
		}
		parts[idx++] = _wtoi(token.c_str());
		if (dot == std::wstring::npos) break;
		start = dot + 1;
	}
	if (idx == 0) return false;
	*out = {parts[0], parts[1], parts[2]};
	return true;
}

bool IsNewerVersion(const std::wstring& latestTag) {
	std::array<int, 3> latest = {0, 0, 0};
	if (!ParseSemver(latestTag, &latest)) return false;
	std::array<int, 3> current = {APP_VERSION_MAJOR, APP_VERSION_MINOR, APP_VERSION_PATCH};
	return latest > current;
}

bool HttpsGetToBuffer(const std::wstring& url, const wchar_t* acceptHeader,
					  std::string* outBytes, std::wstring* outError) {
	URL_COMPONENTS uc = {};
	uc.dwStructSize = sizeof(uc);
	wchar_t host[256] = {};
	wchar_t path[2048] = {};
	uc.lpszHostName = host;
	uc.dwHostNameLength = 256;
	uc.lpszUrlPath = path;
	uc.dwUrlPathLength = 2048;

	if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc) ||
		uc.nScheme != INTERNET_SCHEME_HTTPS) {
		*outError = L"Invalid HTTPS URL.";
		return false;
	}

	HINTERNET hSession = WinHttpOpen(L"VocabManager/" APP_VERSION_WSTR,
									 WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
									 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if (!hSession) {
		*outError = L"Failed to initialize WinHTTP.";
		return false;
	}

	DWORD timeoutMs = 20000;
	WinHttpSetTimeouts(hSession, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

	HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
	HINTERNET hRequest = nullptr;
	if (hConnect) {
		hRequest = WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
									  WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
	}

	bool ok = false;
	if (hRequest) {
		DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
		WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

		std::wstring headers;
		if (acceptHeader && *acceptHeader) {
			headers = std::wstring(L"Accept: ") + acceptHeader + L"\r\n";
		}

		if (WinHttpSendRequest(hRequest, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
							   headers.empty() ? 0 : static_cast<DWORD>(headers.size()),
							   WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
			WinHttpReceiveResponse(hRequest, nullptr)) {
			DWORD status = 0;
			DWORD statusSize = sizeof(status);
			WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
								WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);

			std::string body;
			DWORD avail = 0;
			while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
				std::vector<char> chunk(avail);
				DWORD read = 0;
				if (!WinHttpReadData(hRequest, chunk.data(), avail, &read) || read == 0) break;
				body.append(chunk.data(), read);
			}

			if (status >= 200 && status < 300) {
				*outBytes = std::move(body);
				ok = true;
			} else {
				*outError = L"GitHub returned HTTP " + std::to_wstring(status) + L".";
			}
		} else {
			*outError = L"Could not connect to GitHub (error " + std::to_wstring(GetLastError()) + L").";
		}
	} else {
		*outError = L"Failed to create HTTP request.";
	}

	if (hRequest) WinHttpCloseHandle(hRequest);
	if (hConnect) WinHttpCloseHandle(hConnect);
	WinHttpCloseHandle(hSession);
	return ok;
}

bool ComputeSha256Hex(const std::string& data, std::wstring* outHex) {
	BCRYPT_ALG_HANDLE hAlg = nullptr;
	BCRYPT_HASH_HANDLE hHash = nullptr;
	if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
		return false;

	DWORD hashLen = 0, cbData = 0;
	bool ok = false;
	if (BCRYPT_SUCCESS(BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen),
										 sizeof(hashLen), &cbData, 0)) &&
		BCRYPT_SUCCESS(BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0))) {
		if (BCRYPT_SUCCESS(BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
										  static_cast<ULONG>(data.size()), 0))) {
			std::vector<UCHAR> digest(hashLen);
			if (BCRYPT_SUCCESS(BCryptFinishHash(hHash, digest.data(), hashLen, 0))) {
				static const wchar_t kHex[] = L"0123456789abcdef";
				outHex->clear();
				outHex->reserve(hashLen * 2);
				for (UCHAR b : digest) {
					outHex->push_back(kHex[(b >> 4) & 0xF]);
					outHex->push_back(kHex[b & 0xF]);
				}
				ok = true;
			}
		}
	}
	if (hHash) BCryptDestroyHash(hHash);
	if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
	return ok;
}

std::wstring NormalizeSha256(std::wstring s) {
	if (s.rfind(L"sha256:", 0) == 0) s = s.substr(7);
	std::wstring out;
	for (wchar_t c : s) {
		if (std::iswalnum(c)) out.push_back(static_cast<wchar_t>(std::towlower(c)));
		else if (!std::iswspace(c)) break;
	}
	return out.size() == 64 ? out : L"";
}

UpdateCheckResult RunUpdateCheck(bool silent) {
	UpdateCheckResult res;
	res.silent = silent;

	std::wstring apiUrl = std::wstring(L"https://api.github.com/repos/") +
						  GITHUB_REPO_OWNER + L"/" + GITHUB_REPO_NAME + L"/releases/latest";
	std::string body;
	if (!HttpsGetToBuffer(apiUrl, L"application/vnd.github+json", &body, &res.error)) {
		return res;
	}

	bool parsedOk = false;
	json::Value root = json::parse(body, &parsedOk);
	if (!parsedOk || !root.isObject()) {
		res.error = L"Invalid JSON response from GitHub.";
		return res;
	}

	const json::Value* tagVal = root.find("tag_name");
	if (!tagVal || !tagVal->isString()) {
		res.error = L"Release metadata is missing tag_name.";
		return res;
	}

	res.latestVersion = Utf8ToWide(tagVal->asString());
	res.success = true;
	if (!IsNewerVersion(res.latestVersion)) {
		res.updateAvailable = false;
		return res;
	}

	std::wstring shaAssetUrl;
	const json::Value* assets = root.find("assets");
	if (assets && assets->isArray()) {
		for (const json::Value& asset : assets->asArray()) {
			const json::Value* nameVal = asset.find("name");
			const json::Value* urlVal = asset.find("browser_download_url");
			if (!nameVal || !nameVal->isString() || !urlVal || !urlVal->isString()) continue;
			const std::string& name = nameVal->asString();
			if (name == "VocabManagerSetup.exe") {
				res.downloadUrl = Utf8ToWide(urlVal->asString());
				const json::Value* digestVal = asset.find("digest");
				if (digestVal && digestVal->isString()) {
					res.expectedSha256 = NormalizeSha256(Utf8ToWide(digestVal->asString()));
				}
			} else if (name == "VocabManagerSetup.exe.sha256") {
				shaAssetUrl = Utf8ToWide(urlVal->asString());
			}
		}
	}

	if (res.downloadUrl.empty()) {
		res.success = false;
		res.error = L"A new release (" + res.latestVersion +
					L") exists, but VocabManagerSetup.exe was not found in its assets.";
		return res;
	}

	if (res.expectedSha256.empty() && !shaAssetUrl.empty()) {
		std::string shaBody;
		std::wstring shaErr;
		if (HttpsGetToBuffer(shaAssetUrl, L"application/octet-stream", &shaBody, &shaErr)) {
			res.expectedSha256 = NormalizeSha256(Utf8ToWide(shaBody));
		}
	}

	res.updateAvailable = true;
	return res;
}

}  // namespace

void CheckForUpdatesAsync(HWND notifyHwnd, bool silent) {
	std::thread([notifyHwnd, silent]() {
		auto* res = new UpdateCheckResult(RunUpdateCheck(silent));
		if (!PostMessageW(notifyHwnd, WM_APP_UPDATE_RESULT, silent ? 1 : 0, reinterpret_cast<LPARAM>(res))) {
			delete res;
		}
	}).detach();
}

bool DownloadAndInstallUpdate(HWND owner, const UpdateCheckResult& info) {
	std::string installerBytes;
	std::wstring err;
	if (!HttpsGetToBuffer(info.downloadUrl, L"application/octet-stream", &installerBytes, &err)) {
		MessageBoxW(owner, (L"Failed to download update:\n" + err).c_str(),
					L"Update Error", MB_OK | MB_ICONERROR);
		return false;
	}

	if (!info.expectedSha256.empty()) {
		std::wstring actualSha;
		if (!ComputeSha256Hex(installerBytes, &actualSha) || actualSha != info.expectedSha256) {
			MessageBoxW(owner,
						L"Downloaded installer failed SHA-256 verification. Update aborted.",
						L"Security Error", MB_OK | MB_ICONERROR);
			return false;
		}
	}

	wchar_t tempDir[MAX_PATH] = {};
	DWORD len = GetTempPathW(MAX_PATH, tempDir);
	if (len == 0 || len >= MAX_PATH) {
		MessageBoxW(owner, L"Could not locate Windows temp folder.", L"Update Error", MB_OK | MB_ICONERROR);
		return false;
	}

	std::wstring installerPath = std::wstring(tempDir) + L"VocabManagerSetup.exe";
	HANDLE hFile = CreateFileW(installerPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
							   FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hFile == INVALID_HANDLE_VALUE) {
		MessageBoxW(owner, L"Could not write installer to temp folder.", L"Update Error", MB_OK | MB_ICONERROR);
		return false;
	}

	DWORD written = 0;
	BOOL wroteOk = WriteFile(hFile, installerBytes.data(), static_cast<DWORD>(installerBytes.size()),
							 &written, nullptr);
	CloseHandle(hFile);
	if (!wroteOk || written != installerBytes.size()) {
		MessageBoxW(owner, L"Failed while writing installer file.", L"Update Error", MB_OK | MB_ICONERROR);
		return false;
	}

	HINSTANCE rc = ShellExecuteW(owner, L"open", installerPath.c_str(), L"/SILENT", nullptr, SW_SHOWNORMAL);
	if (reinterpret_cast<INT_PTR>(rc) <= 32) {
		MessageBoxW(owner, L"Failed to launch VocabManagerSetup.exe.", L"Update Error", MB_OK | MB_ICONERROR);
		return false;
	}

	return true;
}
