#include "app.h"

#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "api.h"
#include "config.h"
#include "exports.h"
#include "updater.h"
#include "version.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")

namespace {

constexpr wchar_t kAppTitle[] = L"Vocabulary Manager";
constexpr wchar_t kDictionaryApiError[] = L"Could not fetch meaning from the dictionary.";

// Control ids
constexpr int IDC_LIST = 2000;
constexpr int IDC_SEARCH_EDIT = 2001;
constexpr int IDC_SEARCH_BTN = 2002;
constexpr int IDC_WORD_EDIT = 2003;
constexpr int IDC_MEANING_EDIT = 2004;
constexpr int IDC_LANG_COMBO = 2005;
constexpr int IDC_POS_COMBO = 2006;
constexpr int IDC_ADD_BTN = 2007;
constexpr int IDC_EDIT_BTN = 2008;
constexpr int IDC_DELETE_BTN = 2009;
constexpr int IDC_DEFS_BTN = 2010;

// Menu ids
constexpr int IDM_EXPORT_PDF = 3001;
constexpr int IDM_EXPORT_XLSX = 3002;
constexpr int IDM_EXIT = 3003;
constexpr int IDM_TEST_CONN = 3004;
constexpr int IDM_APIKEY_SETTINGS = 3005;
constexpr int IDM_REFRESH = 3006;
constexpr int IDM_ABOUT = 3007;
constexpr int IDM_CHECK_UPDATES = 3008;
constexpr int WM_APP_ADDWORD = WM_APP + 1;

const wchar_t* kPosValues[] = {L"NOUN", L"VERB", L"ADJECTIVE", L"ADVERB",
							   L"PRONOUN", L"PREPOSITION", L"CONJUNCTION", L"INTERJECTION"};

HWND g_hMain, g_hList, g_hSearchEdit, g_hSearchBtn, g_hWordEdit, g_hMeaningEdit;
HWND g_hLangCombo, g_hPosCombo, g_hAddBtn, g_hEditBtn, g_hDeleteBtn, g_hDefsBtn, g_hStatus;
HWND g_lblSearch, g_lblWord, g_lblMeaning, g_lblLang, g_lblType;
HFONT g_hFont = nullptr;
HBRUSH g_hBackBrush = nullptr;
int g_dpi = 96;

std::wstring g_serverUrl, g_apiKey;
std::vector<ApiWord> g_words;
std::vector<ApiLanguage> g_languages;
std::vector<const ApiWord*> g_visible;
int g_editId = 0;  // non-zero while editing an existing word through the input row

int S(int v) { return MulDiv(v, g_dpi, 96); }

void SetStatus(const std::wstring& text) {
	SendMessageW(g_hStatus, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

std::wstring GetText(HWND hwnd) {
	int len = GetWindowTextLengthW(hwnd);
	std::wstring buf(len, L'\0');
	GetWindowTextW(hwnd, buf.data(), len + 1);
	return buf;
}

void SetText(HWND hwnd, const std::wstring& text) { SetWindowTextW(hwnd, text.c_str()); }

// --- list population --------------------------------------------------------

int LanguageComboSelection() {  // 0 = all languages
	int sel = static_cast<int>(SendMessageW(g_hLangCombo, CB_GETCURSEL, 0, 0));
	return sel < 1 ? 0 : sel;
}

void RepopulateList() {
	ListView_DeleteAllItems(g_hList);
	g_visible.clear();

	std::wstring search = GetText(g_hSearchEdit);
	std::transform(search.begin(), search.end(), search.begin(), ::towlower);
	int langSel = LanguageComboSelection();
	int langFilter = (langSel > 0 && langSel - 1 < static_cast<int>(g_languages.size()))
						 ? g_languages[langSel - 1].id
						 : 0;

	for (const ApiWord& w : g_words) {
		if (langFilter && w.languageId != langFilter) continue;
		if (!search.empty()) {
			std::wstring hay = w.word;
			std::transform(hay.begin(), hay.end(), hay.begin(), ::towlower);
			if (hay.find(search) == std::wstring::npos) continue;
		}
		g_visible.push_back(&w);
	}

	LVITEMW item = {};
	item.mask = LVIF_TEXT | LVIF_PARAM;
	for (int i = 0; i < static_cast<int>(g_visible.size()); ++i) {
		const ApiWord* w = g_visible[i];
		item.iItem = i;
		item.iSubItem = 0;
		item.pszText = const_cast<LPWSTR>(w->word.c_str());
		item.lParam = static_cast<LPARAM>(w->id);
		int idx = ListView_InsertItem(g_hList, &item);
		ListView_SetItemText(g_hList, idx, 1, const_cast<LPWSTR>(w->meaning.c_str()));
		ListView_SetItemText(g_hList, idx, 2, const_cast<LPWSTR>(w->partOfSpeech.c_str()));
		std::wstring langName;
		for (const ApiLanguage& l : g_languages)
			if (l.id == w->languageId) langName = l.name;
		ListView_SetItemText(g_hList, idx, 3, const_cast<LPWSTR>(langName.c_str()));
	}

	SetStatus(std::to_wstring(g_visible.size()) + L" of " + std::to_wstring(g_words.size()) +
			  L" words" + (g_editId ? L"  (editing)" : L""));
}

void FillLanguageCombo(int keepLanguageId) {
	wchar_t prev[128] = {};
	int prevSel = static_cast<int>(SendMessageW(g_hLangCombo, CB_GETCURSEL, 0, 0));
	if (prevSel >= 0)
		SendMessageW(g_hLangCombo, CB_GETLBTEXT, prevSel, reinterpret_cast<LPARAM>(prev));
	SendMessageW(g_hLangCombo, CB_RESETCONTENT, 0, 0);
	SendMessageW(g_hLangCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"All languages"));
	for (const ApiLanguage& l : g_languages)
		SendMessageW(g_hLangCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(l.name.c_str()));

	int select = 0;
	if (keepLanguageId > 0) {
		for (size_t i = 0; i < g_languages.size(); ++i)
			if (g_languages[i].id == keepLanguageId) select = static_cast<int>(i) + 1;
	} else if (prev[0]) {
		for (size_t i = 0; i < g_languages.size(); ++i)
			if (wcscmp(g_languages[i].name.c_str(), prev) == 0) select = static_cast<int>(i) + 1;
	}
	SendMessageW(g_hLangCombo, CB_SETCURSEL, select, 0);
}

int TargetLanguageId() {  // 0 = account default
	int langSel = LanguageComboSelection();
	if (langSel > 0 && langSel - 1 < static_cast<int>(g_languages.size()))
		return g_languages[langSel - 1].id;
	return 0;
}

// --- editing mode -----------------------------------------------------------

void ExitEditMode() {
	if (!g_editId) return;
	g_editId = 0;
	SetText(g_hAddBtn, L"Add Word");
	SetText(g_hEditBtn, L"Edit Word");
	SetText(g_hWordEdit, L"");
	SetText(g_hMeaningEdit, L"");
	SendMessageW(g_hPosCombo, CB_SETCURSEL, 0, 0);
}

void EnterEditMode(const ApiWord* w) {
	g_editId = w->id;
	SetText(g_hAddBtn, L"Save Changes");
	SetText(g_hEditBtn, L"Cancel Edit");
	SetText(g_hWordEdit, w->word);
	SetText(g_hMeaningEdit, w->meaning);
	FillLanguageCombo(w->languageId);
	int posSel = 0;
	for (int i = 0; i < 8; ++i)
		if (w->partOfSpeech == kPosValues[i]) posSel = i + 1;
	SendMessageW(g_hPosCombo, CB_SETCURSEL, posSel, 0);
	SetFocus(g_hWordEdit);
	SendMessageW(g_hWordEdit, EM_SETSEL, 0, -1);
	SetStatus(L"Editing \"" + w->word + L"\" — press Save Changes when done");
}

// --- data operations --------------------------------------------------------

class BusyCursor {
public:
	BusyCursor() {
		g_prev_ = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
	}
	~BusyCursor() { SetCursor(g_prev_); }

private:
	HCURSOR g_prev_;
};

int SelectedWordIndex() {  // index into g_visible, or -1
	int idx = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
	return idx;
}

const ApiWord* SelectedWord() {
	int idx = SelectedWordIndex();
	if (idx < 0 || idx >= static_cast<int>(g_visible.size())) return nullptr;
	return g_visible[idx];
}

ZnotesApi MakeApi() { return ZnotesApi(g_serverUrl, g_apiKey); }

bool RefreshData() {
	if (g_apiKey.empty()) return false;
	BusyCursor busy;
	ZnotesApi api = MakeApi();
	std::vector<ApiLanguage> languages;
	std::vector<ApiWord> words;
	std::wstring error;
	if (!api.ListLanguages(&languages, &error) || !api.ListWords(&words, &error)) {
		MessageBoxW(g_hMain, error.c_str(), L"Connection Error", MB_OK | MB_ICONERROR);
		return false;
	}
	g_languages = std::move(languages);
	g_words = std::move(words);
	std::sort(g_words.begin(), g_words.end(), [](const ApiWord& a, const ApiWord& b) {
		return _wcsicmp(a.word.c_str(), b.word.c_str()) < 0;
	});
	ExitEditMode();
	FillLanguageCombo(0);
	RepopulateList();
	return true;
}

std::wstring AutoFetchMeaning(const std::wstring& word) {
	std::vector<std::wstring> defs;
	std::wstring error;
	if (MakeApi().FetchDefinitions(word, &defs, &error) && !defs.empty())
		return defs.front();
	return L"";
}

void AddOrSaveWord() {
	std::wstring word = GetText(g_hWordEdit);
	// trim
	size_t b = word.find_first_not_of(L" \t");
	size_t e = word.find_last_not_of(L" \t");
	word = (b == std::wstring::npos) ? L"" : word.substr(b, e - b + 1);
	if (word.empty()) {
		MessageBoxW(g_hMain, L"Please provide a word.", L"Input Error", MB_OK | MB_ICONWARNING);
		return;
	}
	std::wstring meaning = GetText(g_hMeaningEdit);

	int posSel = static_cast<int>(SendMessageW(g_hPosCombo, CB_GETCURSEL, 0, 0));
	std::wstring pos = (posSel >= 1 && posSel <= 8) ? kPosValues[posSel - 1] : L"";
	int languageId = TargetLanguageId();

	if (meaning.empty() && !g_editId) {
		BusyCursor busy;
		meaning = AutoFetchMeaning(word);
		if (meaning.empty()) {
			MessageBoxW(g_hMain, kDictionaryApiError, L"Fetch Error", MB_OK | MB_ICONWARNING);
			return;
		}
		SetText(g_hMeaningEdit, meaning);
	}
	if (meaning.empty()) {
		MessageBoxW(g_hMain, L"Please provide a meaning.", L"Input Error", MB_OK | MB_ICONWARNING);
		return;
	}

	BusyCursor busy;
	ZnotesApi api = MakeApi();
	std::wstring error;
	bool ok;
	if (g_editId) {
		ApiWord updated;
		ok = api.UpdateWord(g_editId, word, meaning, pos, languageId, &updated, &error);
	} else {
		ApiWord added;
		ok = api.AddWord(word, meaning, pos, languageId, &added, &error);
	}
	if (!ok) {
		MessageBoxW(g_hMain, error.c_str(), L"Error", MB_OK | MB_ICONERROR);
		return;
	}
	bool wasEditing = g_editId != 0;
	ExitEditMode();
	if (!wasEditing) {  // clear the input row after a successful add
		SetText(g_hWordEdit, L"");
		SetText(g_hMeaningEdit, L"");
		SendMessageW(g_hPosCombo, CB_SETCURSEL, 0, 0);
	}
	if (RefreshData()) SetStatus(wasEditing ? L"Word updated" : L"Word added: " + word);
}

void DeleteSelectedWord() {
	const ApiWord* w = SelectedWord();
	if (!w) {
		MessageBoxW(g_hMain, L"Please select a word to delete.", L"Selection Error",
					MB_OK | MB_ICONWARNING);
		return;
	}
	std::wstring prompt = L"Delete \"" + w->word + L"\" from your vocabulary?";
	if (MessageBoxW(g_hMain, prompt.c_str(), L"Delete Word", MB_YESNO | MB_ICONQUESTION) != IDYES)
		return;
	BusyCursor busy;
	ZnotesApi api = MakeApi();
	std::wstring error;
	if (!api.DeleteWord(w->id, &error)) {
		MessageBoxW(g_hMain, error.c_str(), L"Error", MB_OK | MB_ICONERROR);
		return;
	}
	ExitEditMode();
	if (RefreshData()) SetStatus(L"Word deleted");
}

LRESULT CALLBACK DefsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	switch (msg) {
		case WM_CLOSE:
			DestroyWindow(hwnd);
			return 0;
		case WM_COMMAND:
			if (LOWORD(wParam) == IDOK) {
				DestroyWindow(hwnd);
				return 0;
			}
			break;
		case WM_DESTROY:
			EnableWindow(GetWindow(hwnd, GW_OWNER), TRUE);
			SetFocus(GetWindow(hwnd, GW_OWNER));
			return 0;
	}
	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ShowDefinitions() {
	const ApiWord* w = SelectedWord();
	if (!w) {
		MessageBoxW(g_hMain, L"Please select a word to view its definitions.",
					L"Selection Error", MB_OK | MB_ICONWARNING);
		return;
	}

	std::wstring langName;
	for (const ApiLanguage& l : g_languages) {
		if (l.id == w->languageId) {
			langName = l.name;
			break;
		}
	}
	if (!langName.empty() && _wcsicmp(langName.c_str(), L"English") != 0 &&
		_wcsicmp(langName.c_str(), L"en") != 0) {
		MessageBoxW(g_hMain,
					(L"Dictionary definitions are currently only supported for English words.\n\n"
					 L"Selected word language: " + langName)
						.c_str(),
					L"Unsupported Language", MB_OK | MB_ICONINFORMATION);
		return;
	}

	std::vector<std::wstring> defs;
	{
		BusyCursor busy;
		std::wstring error;
		if (!MakeApi().FetchDefinitions(w->word, &defs, &error)) {
			MessageBoxW(g_hMain, error.c_str(), L"Error", MB_OK | MB_ICONERROR);
			return;
		}
	}

	std::wstring text = w->word + L"\r\n\r\n";
	for (size_t i = 0; i < defs.size(); ++i)
		text += std::to_wstring(i + 1) + L". " + defs[i] + L"\r\n\r\n";

	std::wstring title = L"Definitions and Examples for '" + w->word + L"'";
	int pad = S(10);
	int width = S(620), height = S(520);
	RECT work = {};
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
	int x = work.left + (work.right - work.left - width) / 2;
	int y = work.top + (work.bottom - work.top - height) / 2;

	HINSTANCE inst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(g_hMain, GWLP_HINSTANCE));
	static bool classRegistered = false;
	if (!classRegistered) {
		WNDCLASSW wc = {};
		wc.lpfnWndProc = DefsWndProc;
		wc.hInstance = inst;
		wc.lpszClassName = L"VocabManagerDefsDlg";
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.hbrBackground = g_hBackBrush;
		RegisterClassW(&wc);
		classRegistered = true;
	}

	EnableWindow(g_hMain, FALSE);
	HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"VocabManagerDefsDlg", title.c_str(),
							   WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, width, height,
							   g_hMain, nullptr, inst, nullptr);

	HWND textWidget = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", text.c_str(),
									  WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
										  ES_READONLY | ES_AUTOVSCROLL,
									  pad, pad, width - 2 * pad, height - 3 * pad - S(30),
									  dlg, nullptr, nullptr, nullptr);
	SendMessageW(textWidget, WM_SETFONT, reinterpret_cast<WPARAM>(g_hFont), TRUE);
	HWND closeBtn = CreateWindowExW(0, L"BUTTON", L"Close",
									WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
									width / 2 - S(40), height - pad - S(28), S(80), S(28),
									dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)),
									nullptr, nullptr);
	SendMessageW(closeBtn, WM_SETFONT, reinterpret_cast<WPARAM>(g_hFont), TRUE);

	ShowWindow(dlg, SW_SHOW);
	SetFocus(closeBtn);
	MSG msg;
	while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
		if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) break;
		if (IsDialogMessageW(dlg, &msg)) continue;
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
	if (IsWindow(dlg)) DestroyWindow(dlg);
	EnableWindow(g_hMain, TRUE);
	SetFocus(g_hMain);
}

void TestConnection() {
	BusyCursor busy;
	ZnotesApi api = MakeApi();
	std::vector<ApiLanguage> langs;
	std::wstring error;
	if (api.ListLanguages(&langs, &error)) {
		std::wstring msg = L"Connection is active. " + std::to_wstring(g_words.size()) +
						   L" words in " + std::to_wstring(g_languages.size()) +
						   L" language(s).";
		MessageBoxW(g_hMain, msg.c_str(), L"Connection", MB_OK | MB_ICONINFORMATION);
	} else {
		MessageBoxW(g_hMain, error.c_str(), L"Connection", MB_OK | MB_ICONERROR);
	}
}

void ExportPdf() {
	int exported = 0;
	if (ExportToPdf(g_hMain, g_words, g_languages, &exported))
		SetStatus(L"Exported " + std::to_wstring(exported) + L" words to PDF");
}

void ExportXlsx() {
	int exported = 0;
	if (ExportToXlsx(g_hMain, g_words, g_languages, &exported))
		SetStatus(L"Exported " + std::to_wstring(exported) + L" words to XLSX");
}

// --- connection dialog ------------------------------------------------------

struct ConnState {
	std::wstring url, key;
	bool connected = false;
};

LRESULT CALLBACK ConnWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	static ConnState* state = nullptr;
	static HWND urlEdit, keyEdit;
	switch (msg) {
		case WM_CREATE: {
			auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
			state = reinterpret_cast<ConnState*>(cs->lpCreateParams);
			HINSTANCE inst = GetModuleHandleW(nullptr);
			int pad = S(10), rowH = S(24), labelW = S(90);
			int y = pad;
			CreateWindowExW(0, L"STATIC", L"znotes server URL:", WS_CHILD | WS_VISIBLE, pad,
							y + 2, labelW, rowH, hwnd, nullptr, inst, nullptr);
			urlEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", state->url.c_str(),
									  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
									  pad + labelW + pad, y, S(280), rowH, hwnd,
									  reinterpret_cast<HMENU>(static_cast<INT_PTR>(101)), inst, nullptr);
			y += rowH + pad;
			CreateWindowExW(0, L"STATIC", L"API key:", WS_CHILD | WS_VISIBLE, pad, y + 2,
							labelW, rowH, hwnd, nullptr, inst, nullptr);
			keyEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
									  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP | ES_PASSWORD,
									  pad + labelW + pad, y, S(280), rowH, hwnd,
									  reinterpret_cast<HMENU>(static_cast<INT_PTR>(102)), inst, nullptr);
			y += rowH + pad;
			CreateWindowExW(0, L"BUTTON", L"Connect",
							WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP, pad, y,
							S(90), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)), inst, nullptr);
			CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
							pad + S(100), y, S(90), S(26), hwnd,
							reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDCANCEL)), inst, nullptr);
			SendMessageW(GetDlgItem(hwnd, 102), EM_SETPASSWORDCHAR, L'*', 0);
			SetFocus(keyEdit);
			SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
			return 0;
		}
		case WM_COMMAND:
			if (LOWORD(wParam) == IDCANCEL) {
				DestroyWindow(hwnd);
				return 0;
			}
			if (LOWORD(wParam) == IDOK) {
				state->url = GetText(urlEdit);
				state->key = GetText(keyEdit);
				if (state->url.empty() || state->key.empty()) {
					MessageBoxW(hwnd, L"Please fill in both the server URL and your API key.",
								L"Input Error", MB_OK | MB_ICONWARNING);
					return 0;
				}
				ZnotesApi api(state->url, state->key);
				std::vector<ApiLanguage> langs;
				std::wstring error;
				SetCursor(LoadCursorW(nullptr, IDC_WAIT));
				bool ok = api.ListLanguages(&langs, &error);
				SetCursor(LoadCursorW(nullptr, IDC_ARROW));
				if (!ok) {
					MessageBoxW(hwnd, error.c_str(), L"Connection Failed", MB_OK | MB_ICONERROR);
					return 0;
				}
				state->connected = true;
				DestroyWindow(hwnd);
				return 0;
			}
			break;
		case WM_CLOSE:
			DestroyWindow(hwnd);
			return 0;
	}
	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ShowConnectionDialog() {
	HINSTANCE inst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(g_hMain, GWLP_HINSTANCE));
	static bool classRegistered = false;
	if (!classRegistered) {
		WNDCLASSW wc = {};
		wc.lpfnWndProc = ConnWndProc;
		wc.hInstance = inst;
		wc.lpszClassName = L"VocabManagerConnDlg";
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.hbrBackground = g_hBackBrush;
		RegisterClassW(&wc);
		classRegistered = true;
	}

	int width = S(430), height = S(180);
	RECT work = {};
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
	int x = work.left + (work.right - work.left - width) / 2;
	int y = work.top + (work.bottom - work.top - height) / 2;

	ConnState state;
	state.url = g_serverUrl;
	EnableWindow(g_hMain, FALSE);
	HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"VocabManagerConnDlg",
							   L"Connect to znotes",
							   WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, width, height,
							   g_hMain, nullptr, inst, &state);
	ShowWindow(dlg, SW_SHOW);
	MSG msg;
	while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
		if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) break;
		if (IsDialogMessageW(dlg, &msg)) continue;
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
	if (IsWindow(dlg)) DestroyWindow(dlg);
	EnableWindow(g_hMain, TRUE);
	SetFocus(g_hMain);
	if (state.connected) {
		g_serverUrl = state.url;
		g_apiKey = state.key;
		SaveConfig({g_serverUrl, g_apiKey});
	}
	return state.connected;
}

void OpenConnectionSettings() {
	if (ShowConnectionDialog()) RefreshData();
}

// --- main window ------------------------------------------------------------

void BuildMenu(HWND hwnd) {
	HMENU menu = CreateMenu();
	HMENU fileMenu = CreatePopupMenu();
	HMENU exportMenu = CreatePopupMenu();
	AppendMenuW(exportMenu, MF_STRING, IDM_EXPORT_PDF, L"Export to PDF");
	AppendMenuW(exportMenu, MF_STRING, IDM_EXPORT_XLSX, L"Export to XLSX");
	AppendMenuW(fileMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(exportMenu), L"Export");
	AppendMenuW(fileMenu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(fileMenu, MF_STRING, IDM_EXIT, L"Exit");
	AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fileMenu), L"File");

	HMENU connMenu = CreatePopupMenu();
	AppendMenuW(connMenu, MF_STRING, IDM_TEST_CONN, L"Test Connection");
	AppendMenuW(connMenu, MF_STRING, IDM_APIKEY_SETTINGS, L"API Key Settings...");
	AppendMenuW(connMenu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(connMenu, MF_STRING, IDM_REFRESH, L"Refresh Data");
	AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(connMenu), L"Connection");

	HMENU helpMenu = CreatePopupMenu();
	AppendMenuW(helpMenu, MF_STRING, IDM_CHECK_UPDATES, L"Check for Updates...");
	AppendMenuW(helpMenu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(helpMenu, MF_STRING, IDM_ABOUT, L"About App");
	AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(helpMenu), L"Help");

	SetMenu(hwnd, menu);
}

void LayoutControls() {
	RECT rc;
	GetClientRect(g_hMain, &rc);
	int w = rc.right, h = rc.bottom;
	int pad = S(10);
	int gap = S(8);
	int lblGap = S(6);
	int rowH = S(28);
	int comboYOffset = S(2);

	SendMessageW(g_hStatus, WM_SIZE, 0, 0);
	RECT statusRect;
	GetWindowRect(g_hStatus, &statusRect);
	int statusH = statusRect.bottom - statusRect.top;

	int bottomAreaH = rowH * 2 + pad * 3;
	int listY = pad;
	int listH = h - statusH - bottomAreaH - pad;
	if (listH < S(80)) listH = S(80);
	MoveWindow(g_hList, pad, listY, std::max(S(100), w - 2 * pad), listH, TRUE);

	// Row 1: Search bar on the left, list-selection actions on the right.
	int row1Y = listY + listH + pad;
	int searchLblW = S(48);
	int searchBtnW = S(76);
	int editBtnW = S(90);
	int deleteBtnW = S(96);
	int defsBtnW = S(122);
	int rightGroupW = editBtnW + gap + deleteBtnW + gap + defsBtnW;

	int searchEditX = pad + searchLblW + lblGap;
	int rightGroupX = w - pad - rightGroupW;
	int searchEditW = rightGroupX - S(16) - searchBtnW - gap - searchEditX;
	if (searchEditW < S(120)) searchEditW = S(120);
	int searchBtnX = searchEditX + searchEditW + gap;

	MoveWindow(g_lblSearch, pad, row1Y, searchLblW, rowH, TRUE);
	MoveWindow(g_hSearchEdit, searchEditX, row1Y, searchEditW, rowH, TRUE);
	MoveWindow(g_hSearchBtn, searchBtnX, row1Y, searchBtnW, rowH, TRUE);

	MoveWindow(g_hEditBtn, rightGroupX, row1Y, editBtnW, rowH, TRUE);
	MoveWindow(g_hDeleteBtn, rightGroupX + editBtnW + gap, row1Y, deleteBtnW, rowH, TRUE);
	MoveWindow(g_hDefsBtn, rightGroupX + editBtnW + gap + deleteBtnW + gap, row1Y, defsBtnW, rowH, TRUE);

	// Row 2: Word entry / edit form spanning the full width.
	int row2Y = row1Y + rowH + pad;
	int wordLblW = searchLblW;
	int meaningLblW = S(58);
	int langLblW = S(64);
	int typeLblW = S(36);
	int langComboW = S(130);
	int posComboW = S(115);
	int addBtnW = S(108);

	int fixedW = wordLblW + lblGap + gap + meaningLblW + lblGap + gap +
				 langLblW + lblGap + langComboW + gap +
				 typeLblW + lblGap + posComboW + gap + addBtnW;
	int flexW = (w - 2 * pad) - fixedW;
	if (flexW < S(240)) flexW = S(240);
	int wordEditW = std::max(S(130), (flexW * 35) / 100);
	int meaningEditW = std::max(S(180), flexW - wordEditW);

	int x = pad;
	MoveWindow(g_lblWord, x, row2Y, wordLblW, rowH, TRUE);
	x += wordLblW + lblGap;
	MoveWindow(g_hWordEdit, x, row2Y, wordEditW, rowH, TRUE);
	x += wordEditW + gap;

	MoveWindow(g_lblMeaning, x, row2Y, meaningLblW, rowH, TRUE);
	x += meaningLblW + lblGap;
	MoveWindow(g_hMeaningEdit, x, row2Y, meaningEditW, rowH, TRUE);
	x += meaningEditW + gap;

	MoveWindow(g_lblLang, x, row2Y, langLblW, rowH, TRUE);
	x += langLblW + lblGap;
	MoveWindow(g_hLangCombo, x, row2Y + comboYOffset, langComboW, S(200), TRUE);
	x += langComboW + gap;

	MoveWindow(g_lblType, x, row2Y, typeLblW, rowH, TRUE);
	x += typeLblW + lblGap;
	MoveWindow(g_hPosCombo, x, row2Y + comboYOffset, posComboW, S(200), TRUE);
	x += posComboW + gap;

	MoveWindow(g_hAddBtn, x, row2Y, addBtnW, rowH, TRUE);
}

LRESULT CALLBACK EditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
								  UINT_PTR uIdSubclass, DWORD_PTR) {
	if (msg == WM_KEYDOWN && wParam == VK_RETURN) {
		PostMessageW(g_hMain, WM_APP_ADDWORD, 0, 0);
		return 0;
	}
	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK ListSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
								  UINT_PTR uIdSubclass, DWORD_PTR) {
	if (msg == WM_KEYDOWN && wParam == VK_ESCAPE) {
		ListView_SetItemState(hwnd, -1, 0, LVIS_SELECTED);
		return 0;
	}
	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	switch (msg) {
		case WM_CREATE: {
			g_hMain = hwnd;
			g_hBackBrush = GetSysColorBrush(COLOR_BTNFACE);
			HINSTANCE inst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));

			g_hList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
									  WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL |
										  LVS_SHOWSELALWAYS,
									  0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LIST)),
									  inst, nullptr);
			ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
			LVCOLUMNW col = {};
			col.mask = LVCF_TEXT | LVCF_WIDTH;
			col.pszText = const_cast<LPWSTR>(L"Word");
			col.cx = S(190);
			ListView_InsertColumn(g_hList, 0, &col);
			col.pszText = const_cast<LPWSTR>(L"Meaning");
			col.cx = S(420);
			ListView_InsertColumn(g_hList, 1, &col);
			col.pszText = const_cast<LPWSTR>(L"Part of Speech");
			col.cx = S(110);
			ListView_InsertColumn(g_hList, 2, &col);
			col.pszText = const_cast<LPWSTR>(L"Language");
			col.cx = S(100);
			ListView_InsertColumn(g_hList, 3, &col);

			g_hSearchEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
											WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0,
											hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SEARCH_EDIT)), inst, nullptr);
			g_hSearchBtn = CreateWindowExW(0, L"BUTTON", L"Search",
										   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0,
										   hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SEARCH_BTN)), inst, nullptr);
			g_hWordEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
										  WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0,
										  hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_WORD_EDIT)), inst, nullptr);
			g_hMeaningEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
											 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0,
											 hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MEANING_EDIT)), inst, nullptr);
			g_hLangCombo = CreateWindowExW(0, L"COMBOBOX", L"",
										   WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
										   0, 0, 0, S(200), hwnd,
										   reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LANG_COMBO)), inst, nullptr);
			g_hPosCombo = CreateWindowExW(0, L"COMBOBOX", L"",
										  WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
										  0, 0, 0, S(200), hwnd,
										  reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_POS_COMBO)), inst, nullptr);
			SendMessageW(g_hPosCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(none)"));
			for (const wchar_t* p : kPosValues)
				SendMessageW(g_hPosCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(p));
			SendMessageW(g_hPosCombo, CB_SETCURSEL, 0, 0);

			g_hAddBtn = CreateWindowExW(0, L"BUTTON", L"Add Word",
										WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0, 0, 0,
										hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ADD_BTN)), inst, nullptr);
			g_hEditBtn = CreateWindowExW(0, L"BUTTON", L"Edit Word",
										 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0,
										 hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDIT_BTN)), inst, nullptr);
			g_hDeleteBtn = CreateWindowExW(0, L"BUTTON", L"Delete Word",
										   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0,
										   hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DELETE_BTN)), inst, nullptr);
			g_hDefsBtn = CreateWindowExW(0, L"BUTTON", L"View Definitions",
										 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0,
										 hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEFS_BTN)), inst, nullptr);

			g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"Ready",
										WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
										hwnd, nullptr, inst, nullptr);

			g_lblSearch = CreateWindowExW(0, L"STATIC", L"Search:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
										  0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
			g_lblWord = CreateWindowExW(0, L"STATIC", L"Word:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
										0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
			g_lblMeaning = CreateWindowExW(0, L"STATIC", L"Meaning:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
										   0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
			g_lblLang = CreateWindowExW(0, L"STATIC", L"Language:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
										0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
			g_lblType = CreateWindowExW(0, L"STATIC", L"Type:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
										0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);

			SendMessageW(g_hSearchEdit, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"Filter words..."));
			SendMessageW(g_hWordEdit, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"Enter word..."));
			SendMessageW(g_hMeaningEdit, EM_SETCUEBANNER, FALSE,
						 reinterpret_cast<LPARAM>(L"Meaning (leave blank to auto-fetch)"));

			LOGFONTW lf = {};
			lf.lfHeight = -S(13);
			lf.lfQuality = CLEARTYPE_QUALITY;
			wcscpy_s(lf.lfFaceName, L"Segoe UI");
			g_hFont = CreateFontIndirectW(&lf);
			HWND controls[] = {g_hList, g_hSearchEdit, g_hSearchBtn, g_hWordEdit, g_hMeaningEdit,
							   g_hLangCombo, g_hPosCombo, g_hAddBtn, g_hEditBtn, g_hDeleteBtn,
							   g_hDefsBtn, g_hStatus, g_lblSearch, g_lblWord, g_lblMeaning,
							   g_lblLang, g_lblType};
			for (HWND c : controls) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_hFont), TRUE);

			SetWindowSubclass(g_hWordEdit, EditSubclassProc, 1, 0);
			SetWindowSubclass(g_hMeaningEdit, EditSubclassProc, 2, 0);
			SetWindowSubclass(g_hSearchEdit, EditSubclassProc, 3, 0);
			SetWindowSubclass(g_hList, ListSubclassProc, 4, 0);

			BuildMenu(hwnd);
			return 0;
		}
		case WM_NOTIFY: {
			auto* nm = reinterpret_cast<NMHDR*>(lParam);
			if (nm->idFrom == IDC_LIST && nm->code == NM_DBLCLK) {
				if (reinterpret_cast<NMITEMACTIVATE*>(lParam)->iItem >= 0) ShowDefinitions();
				return 0;
			}
			break;
		}
		case WM_COMMAND: {
			int id = LOWORD(wParam);
			if (id == IDM_EXPORT_PDF) { ExportPdf(); return 0; }
			if (id == IDM_EXPORT_XLSX) { ExportXlsx(); return 0; }
			if (id == IDM_EXIT) { DestroyWindow(hwnd); return 0; }
			if (id == IDM_TEST_CONN) { TestConnection(); return 0; }
			if (id == IDM_APIKEY_SETTINGS) { OpenConnectionSettings(); return 0; }
			if (id == IDM_REFRESH) { RefreshData(); return 0; }
			if (id == IDM_CHECK_UPDATES) {
				SetStatus(L"Checking for updates...");
				CheckForUpdatesAsync(hwnd, false);
				return 0;
			}
			if (id == IDM_ABOUT) {
				MessageBoxW(hwnd,
							L"Vocabulary Manager for znotes\nVersion " APP_VERSION_WSTR L"\n\n"
							L"Manages the vocabulary in your znotes account.\n\n"
							L"Author: Kayden Lee\n\xA9 2024",
							L"About Vocabulary Manager", MB_OK | MB_ICONINFORMATION);
				return 0;
			}
			if (id == IDC_SEARCH_BTN) {
				RepopulateList();
			} else if (id == IDC_SEARCH_EDIT && HIWORD(wParam) == EN_CHANGE) {
				RepopulateList();  // live filtering as the user types
			} else if (id == IDC_ADD_BTN) {
				AddOrSaveWord();
			} else if (id == IDC_EDIT_BTN) {
				if (g_editId) {
					ExitEditMode();
				} else {
					const ApiWord* w = SelectedWord();
					if (!w)
						MessageBoxW(hwnd, L"Please select a word to edit.", L"Selection Error",
									MB_OK | MB_ICONWARNING);
					else
						EnterEditMode(w);
				}
			} else if (id == IDC_DELETE_BTN) {
				DeleteSelectedWord();
			} else if (id == IDC_DEFS_BTN) {
				ShowDefinitions();
			}
			return 0;
		}
		case WM_APP_ADDWORD:
			AddOrSaveWord();
			return 0;
		case WM_APP_UPDATE_RESULT: {
			std::unique_ptr<UpdateCheckResult> res(reinterpret_cast<UpdateCheckResult*>(lParam));
			if (!res) return 0;
			if (!res->success) {
				if (!res->silent) {
					SetStatus(L"Update check failed");
					MessageBoxW(hwnd, res->error.c_str(), L"Update Check", MB_OK | MB_ICONWARNING);
				}
				return 0;
			}
			if (!res->updateAvailable) {
				if (!res->silent) {
					SetStatus(L"You are up to date");
					MessageBoxW(hwnd,
								L"You are running the latest version (v" APP_VERSION_WSTR L").",
								L"No Updates Available", MB_OK | MB_ICONINFORMATION);
				}
				return 0;
			}
			std::wstring msg = L"A new version (" + res->latestVersion +
							   L") is available. You are currently running v" APP_VERSION_WSTR L".\n\n"
							   L"Download and install the update now?";
			if (MessageBoxW(hwnd, msg.c_str(), L"Update Available", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
				SetStatus(L"Downloading update " + res->latestVersion + L"...");
				if (DownloadAndInstallUpdate(hwnd, *res)) {
					PostMessageW(hwnd, WM_CLOSE, 0, 0);
				} else {
					SetStatus(L"Update cancelled or failed");
				}
			}
			return 0;
		}
		case WM_CTLCOLORSTATIC: {
			HDC hdc = reinterpret_cast<HDC>(wParam);
			SetBkMode(hdc, TRANSPARENT);
			SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
			return reinterpret_cast<LRESULT>(g_hBackBrush);
		}
		case WM_SIZE:
			LayoutControls();
			return 0;
		case WM_DESTROY:
			if (g_hFont) DeleteObject(g_hFont);
			PostQuitMessage(0);
			return 0;
	}
	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

int Run(HINSTANCE hInstance, int nCmdShow) {
	(void)nCmdShow;  // the main window always starts maximized, like the original app
	INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
	InitCommonControlsEx(&icc);

	RECT desktop = {};
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &desktop, 0);
	g_dpi = GetDeviceCaps(GetDC(nullptr), LOGPIXELSX);

	WNDCLASSW wc = {};
	wc.lpfnWndProc = MainWndProc;
	wc.hInstance = hInstance;
	wc.lpszClassName = L"VocabManagerMain";
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
	wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
	RegisterClassW(&wc);

	HWND hwnd = CreateWindowExW(0, L"VocabManagerMain", kAppTitle,
								WS_OVERLAPPEDWINDOW,
								desktop.left, desktop.top,
								desktop.right - desktop.left, desktop.bottom - desktop.top,
								nullptr, nullptr, hInstance, nullptr);

	// First-run or missing credentials: show the connection dialog up front,
	// replacing the old license-key window.
	AppConfig config = LoadConfig();
	g_serverUrl = config.serverUrl;
	g_apiKey = config.apiKey;
	if (g_serverUrl.empty()) g_serverUrl = L"http://localhost:3000";

	ShowWindow(hwnd, SW_SHOWMAXIMIZED);
	UpdateWindow(hwnd);

	if (g_apiKey.empty()) {
		if (!ShowConnectionDialog()) {
			MessageBoxW(hwnd,
						L"Vocabulary Manager needs an API key from your znotes account.\n"
						L"Open znotes, go to Settings \x2192 Account \x2192 API Keys, create a key\n"
						L"with vocabulary access, and paste it here.",
						kAppTitle, MB_OK | MB_ICONINFORMATION);
			DestroyWindow(hwnd);
		}
	}

	if (IsWindow(hwnd) && !g_apiKey.empty()) RefreshData();
	if (IsWindow(hwnd)) CheckForUpdatesAsync(hwnd, true);

	MSG msg;
	while (GetMessageW(&msg, nullptr, 0, 0)) {
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
	return static_cast<int>(msg.wParam);
}

