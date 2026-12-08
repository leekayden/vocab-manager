// Application configuration stored as an INI file under %APPDATA%\VocabManager.
#pragma once

#include <string>

struct AppConfig {
	std::wstring serverUrl;
	std::wstring apiKey;
};

// Loads the config; both fields are empty on first run.
AppConfig LoadConfig();

// Persists the config (creating the directory if needed).
void SaveConfig(const AppConfig& config);
