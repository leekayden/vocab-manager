#include "api.h"

#include <windows.h>
#include <winhttp.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "json.hpp"

#pragma comment(lib, "winhttp.lib")

namespace {

std::string WideToUtf8(const std::wstring& s) {
	if (s.empty()) return {};
	int size = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
								   nullptr, 0, nullptr, nullptr);
	std::string out(size, 0);
	WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
						out.data(), size, nullptr, nullptr);
	return out;
}

std::wstring Utf8ToWide(const std::string& s) {
	if (s.empty()) return {};
	int size = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
	std::wstring out(size, 0);
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), size);
	return out;
}

struct UrlParts {
	bool https = true;
	std::wstring host;
	unsigned short port = 0;
	std::wstring basePath;  // e.g. "/znotes" when hosted under a subpath
};

bool SplitServerUrl(const std::wstring& url, UrlParts* out) {
	std::wstring rest = url;
	if (rest.rfind(L"https://", 0) == 0) {
		out->https = true;
		rest = rest.substr(8);
	} else if (rest.rfind(L"http://", 0) == 0) {
		out->https = false;
		rest = rest.substr(7);
	} else {
		return false;
	}
	size_t slash = rest.find(L'/');
	std::wstring hostPart = (slash == std::wstring::npos) ? rest : rest.substr(0, slash);
	out->basePath = (slash == std::wstring::npos) ? L"" : rest.substr(slash);
	while (!out->basePath.empty() && out->basePath.back() == L'/')
		out->basePath.pop_back();

	size_t colon = hostPart.find(L':');
	if (colon == std::wstring::npos) {
		out->host = hostPart;
		out->port = out->https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
	} else {
		out->host = hostPart.substr(0, colon);
		out->port = static_cast<unsigned short>(_wtoi(hostPart.substr(colon + 1).c_str()));
		if (out->port == 0) return false;
	}
	return !out->host.empty();
}

const json::Value* GetMember(const json::Value& v, const char* key) {
	return v.find(key);
}

std::wstring ErrFromStatus(int status, const std::string& body) {
	// The API reports failures as {"error": "..."}.
	bool ok = false;
	json::Value v = json::parse(body, &ok);
	if (ok) {
		if (const json::Value* err = v.find("error"))
			if (err->isString()) return Utf8ToWide(err->asString());
	}
	return L"Server returned HTTP " + std::to_wstring(status);
}

}  // namespace

ZnotesApi::ZnotesApi(std::wstring serverUrl, std::wstring apiKey)
	: serverUrl_(std::move(serverUrl)), apiKey_(std::move(apiKey)) {
	while (!serverUrl_.empty() && serverUrl_.back() == L'/')
		serverUrl_.pop_back();
}

bool ZnotesApi::Request(const wchar_t* method, const std::wstring& path,
						const std::string& jsonBody, std::string* responseBody,
						std::wstring* error, int timeoutMs) {
	UrlParts parts;
	if (!SplitServerUrl(serverUrl_, &parts)) {
		*error = L"Invalid server URL";
		return false;
	}

	bool ok = false;
	HINTERNET hSession = nullptr, hConnect = nullptr, hRequest = nullptr;
	do {
		hSession = WinHttpOpen(L"VocabManager/2.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
							   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!hSession) {
			*error = L"Failed to initialize networking";
			break;
		}
		WinHttpSetTimeouts(hSession, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

		hConnect = WinHttpConnect(hSession, parts.host.c_str(), parts.port, 0);
		if (!hConnect) {
			*error = L"Could not reach " + parts.host + L" — check your connection";
			break;
		}

		std::wstring fullPath = parts.basePath + path;
		DWORD flags = parts.https ? WINHTTP_FLAG_SECURE : 0;
		hRequest = WinHttpOpenRequest(hConnect, method, fullPath.c_str(), nullptr,
									  WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
									  flags);
		if (!hRequest) {
			*error = L"Failed to create request";
			break;
		}

		std::wstring headers =
			L"Authorization: Bearer " + apiKey_ + L"\r\n"
			L"Content-Type: application/json\r\n"
			L"Accept: application/json\r\n";
		const LPVOID bodyPtr = jsonBody.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)jsonBody.data();
		const DWORD bodyLen = static_cast<DWORD>(jsonBody.size());

		if (!WinHttpSendRequest(hRequest, headers.c_str(), -1L, bodyPtr, bodyLen, bodyLen, 0) ||
			!WinHttpReceiveResponse(hRequest, nullptr)) {
			DWORD gle = GetLastError();
			*error = L"Request failed (error " + std::to_wstring(gle) +
					 L") — check the server URL and your connection";
			break;
		}

		DWORD status = 0, size = sizeof(status);
		WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
							WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);

		responseBody->clear();
		for (;;) {
			char buf[16384];
			DWORD read = 0;
			if (!WinHttpReadData(hRequest, buf, sizeof(buf), &read) || read == 0) break;
			responseBody->append(buf, read);
		}

		if (status < 200 || status >= 300) {
			*error = ErrFromStatus(static_cast<int>(status), *responseBody);
			break;
		}
		ok = true;
	} while (false);

	if (hRequest) WinHttpCloseHandle(hRequest);
	if (hConnect) WinHttpCloseHandle(hConnect);
	if (hSession) WinHttpCloseHandle(hSession);
	return ok;
}

bool ZnotesApi::RequestJson(const wchar_t* method, const std::wstring& path,
							const std::string& jsonBody, json::Value* out,
							std::wstring* error, int timeoutMs) {
	std::string body;
	if (!Request(method, path, jsonBody, &body, error, timeoutMs)) return false;
	bool ok = false;
	*out = json::parse(body, &ok);
	if (!ok) {
		*error = L"Server sent an unreadable response";
		return false;
	}
	return true;
}

bool ZnotesApi::ListWords(std::vector<ApiWord>* out, std::wstring* error) {
	json::Value v;
	if (!RequestJson(L"GET", L"/api/mobile/vocabulary", "", &v, error)) return false;
	out->clear();
	if (const json::Value* arr = v.find("vocabulary")) {
		for (const json::Value& item : arr->asArray()) {
			ApiWord w;
			if (const json::Value* f = item.find("id")) w.id = static_cast<int>(f->asNumber());
			if (const json::Value* f = item.find("word")) w.word = Utf8ToWide(f->asString());
			if (const json::Value* f = item.find("meaning")) w.meaning = Utf8ToWide(f->asString());
			if (const json::Value* f = item.find("partOfSpeech"))
				w.partOfSpeech = f->isNull() ? L"" : Utf8ToWide(f->asString());
			if (const json::Value* f = item.find("languageId"))
				w.languageId = static_cast<int>(f->asNumber());
			out->push_back(std::move(w));
		}
	}
	return true;
}

bool ZnotesApi::ListLanguages(std::vector<ApiLanguage>* out, std::wstring* error) {
	json::Value v;
	if (!RequestJson(L"GET", L"/api/mobile/languages", "", &v, error)) return false;
	out->clear();
	if (const json::Value* arr = v.find("languages")) {
		for (const json::Value& item : arr->asArray()) {
			ApiLanguage l;
			if (const json::Value* f = item.find("id")) l.id = static_cast<int>(f->asNumber());
			if (const json::Value* f = item.find("name")) l.name = Utf8ToWide(f->asString());
			out->push_back(std::move(l));
		}
	}
	return true;
}

bool ZnotesApi::CreateLanguage(const std::wstring& name, ApiLanguage* out,
							   std::wstring* error) {
	json::Object body;
	body["name"] = json::Value::MakeString(WideToUtf8(name));
	json::Value v;
	if (!RequestJson(L"POST", L"/api/mobile/languages", json::Value::MakeObject(std::move(body)).dump(), &v, error))
		return false;
	if (const json::Value* f = v.find("language")) {
		if (const json::Value* id = f->find("id")) out->id = static_cast<int>(id->asNumber());
		if (const json::Value* n = f->find("name")) out->name = Utf8ToWide(n->asString());
	}
	return true;
}

bool ZnotesApi::AddWord(const std::wstring& word, const std::wstring& meaning,
						const std::wstring& partOfSpeech, int languageId,
						ApiWord* out, std::wstring* error) {
	json::Object body;
	body["word"] = json::Value::MakeString(WideToUtf8(word));
	body["meaning"] = json::Value::MakeString(WideToUtf8(meaning));
	body["partOfSpeech"] = partOfSpeech.empty()
							   ? json::Value()
							   : json::Value::MakeString(WideToUtf8(partOfSpeech));
	if (languageId > 0) body["languageId"] = json::Value::MakeNumber(languageId);
	json::Value v;
	if (!RequestJson(L"POST", L"/api/mobile/vocabulary", json::Value::MakeObject(std::move(body)).dump(), &v, error))
		return false;
	if (const json::Value* f = v.find("word")) {
		if (const json::Value* id = f->find("id")) out->id = static_cast<int>(id->asNumber());
		out->word = word;
		out->meaning = meaning;
		out->partOfSpeech = partOfSpeech;
		out->languageId = languageId;
	}
	return true;
}

bool ZnotesApi::UpdateWord(int id, const std::wstring& word, const std::wstring& meaning,
						   const std::wstring& partOfSpeech, int languageId,
						   ApiWord* out, std::wstring* error) {
	json::Object body;
	body["word"] = json::Value::MakeString(WideToUtf8(word));
	body["meaning"] = json::Value::MakeString(WideToUtf8(meaning));
	body["partOfSpeech"] = partOfSpeech.empty()
							   ? json::Value()
							   : json::Value::MakeString(WideToUtf8(partOfSpeech));
	if (languageId > 0) body["languageId"] = json::Value::MakeNumber(languageId);
	json::Value v;
	if (!RequestJson(L"PATCH", L"/api/mobile/vocabulary/" + std::to_wstring(id),
					 json::Value::MakeObject(std::move(body)).dump(), &v, error))
		return false;
	out->id = id;
	out->word = word;
	out->meaning = meaning;
	out->partOfSpeech = partOfSpeech;
	out->languageId = languageId;
	return true;
}

bool ZnotesApi::DeleteWord(int id, std::wstring* error) {
	json::Value v;
	return RequestJson(L"DELETE", L"/api/mobile/vocabulary/" + std::to_wstring(id), "", &v, error);
}

bool ZnotesApi::FetchDefinitions(const std::wstring& word,
								 std::vector<std::wstring>* out,
								 std::wstring* error) {
	std::string encoded = WideToUtf8(word);
	// Basic percent-encoding for spaces and a few unsafe characters.
	std::string safe;
	for (char c : encoded) {
		if (isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == '~')
			safe += c;
		else {
			char buf[8];
			snprintf(buf, sizeof(buf), "%%%02X", static_cast<unsigned char>(c));
			safe += buf;
		}
	}

	json::Value v;
	if (!RequestJson(L"GET", L"/api/mobile/dictionary?word=" + Utf8ToWide(safe), "", &v, error, 60000))
		return false;

	out->clear();
	const json::Value* arr = v.find("definitions");
	if (!arr || !arr->isArray() || arr->asArray().empty()) {
		*error = L"No definitions found";
		return false;
	}
	for (const json::Value& d : arr->asArray()) {
		std::wstring pos = L"unknown";
		if (const json::Value* p = d.find("partOfSpeech")) pos = Utf8ToWide(p->asString());
		std::wstring line;
		if (const json::Value* def = d.find("definition"))
			line = L"(" + pos + L") " + Utf8ToWide(def->asString());
		if (const json::Value* ex = d.find("example");
			ex && !ex->isNull() && !ex->asString().empty())
			line += L"\r\n    Example: " + Utf8ToWide(ex->asString());
		if (!line.empty()) out->push_back(std::move(line));
	}
	if (out->empty()) {
		*error = L"No definitions found";
		return false;
	}
	return true;
}
