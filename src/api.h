// REST client for the znotes vocabulary endpoints. Every request carries the
// API key generated in the znotes settings page (Settings → Account → API Keys).
#pragma once

#include <string>
#include <vector>

#include "json.hpp"

struct ApiWord {
	int id = 0;
	std::wstring word;
	std::wstring meaning;
	std::wstring partOfSpeech;
	int languageId = 0;
};

struct ApiLanguage {
	int id = 0;
	std::wstring name;
};

class ZnotesApi {
public:
	ZnotesApi(std::wstring serverUrl, std::wstring apiKey);

	bool ListWords(std::vector<ApiWord>* out, std::wstring* error);
	bool ListLanguages(std::vector<ApiLanguage>* out, std::wstring* error);
	bool CreateLanguage(const std::wstring& name, ApiLanguage* out, std::wstring* error);

	bool AddWord(const std::wstring& word, const std::wstring& meaning,
				 const std::wstring& partOfSpeech, int languageId,
				 ApiWord* out, std::wstring* error);
	bool UpdateWord(int id, const std::wstring& word, const std::wstring& meaning,
					const std::wstring& partOfSpeech, int languageId,
					ApiWord* out, std::wstring* error);
	bool DeleteWord(int id, std::wstring* error);

	// Dictionary lookup, proxied through the znotes server (vocab:read scope)
	// so it works even when the user's network blocks the upstream API.
	bool FetchDefinitions(const std::wstring& word,
						  std::vector<std::wstring>* out,
						  std::wstring* error);

private:
	bool Request(const wchar_t* method, const std::wstring& path,
				 const std::string& jsonBody, std::string* responseBody,
				 std::wstring* error, int timeoutMs = 15000);
	bool RequestJson(const wchar_t* method, const std::wstring& path,
					 const std::string& jsonBody, json::Value* out,
					 std::wstring* error, int timeoutMs = 15000);

	std::wstring serverUrl_;  // no trailing slash, may include scheme/host[:port]/basepath
	std::wstring apiKey_;
};
