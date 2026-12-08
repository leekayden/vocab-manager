// Client-side export to PDF and XLSX, written from scratch so the app has no
// external dependencies. PDF uses the Helvetica core fonts (WinAnsi); XLSX is
// a minimal ZIP container with stored (uncompressed) entries.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "api.h"

bool ExportToPdf(HWND owner, const std::vector<ApiWord>& words,
				 const std::vector<ApiLanguage>& languages, int* exported);
bool ExportToXlsx(HWND owner, const std::vector<ApiWord>& words,
				  const std::vector<ApiLanguage>& languages, int* exported);
