#include "exports.h"

#include <windows.h>
#include <commdlg.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "api.h"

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

std::wstring FileSaveDialog(HWND owner, const wchar_t* filter, const wchar_t* defExt,
							const wchar_t* defName) {
	wchar_t buf[MAX_PATH] = {};
	wcsncpy_s(buf, defName, _TRUNCATE);
	OPENFILENAMEW ofn = {sizeof(ofn)};
	ofn.hwndOwner = owner;
	ofn.lpstrFilter = filter;
	ofn.lpstrFile = buf;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrDefExt = defExt;
	ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
	if (!GetSaveFileNameW(&ofn)) return L"";
	return buf;
}

// --- WinAnsi encoding for the PDF core fonts -------------------------------

int WideToWinAnsi(wchar_t c) {
	if (c >= 0x20 && c <= 0x7E) return static_cast<int>(c);
	switch (c) {
		case 0x20AC: return 0x80;  // €
		case 0x201A: return 0x82;
		case 0x0192: return 0x83;
		case 0x201E: return 0x84;
		case 0x2026: return 0x85;
		case 0x2020: return 0x86;
		case 0x2021: return 0x87;
		case 0x02C6: return 0x88;
		case 0x2030: return 0x89;
		case 0x0160: return 0x8A;
		case 0x2039: return 0x8B;
		case 0x0152: return 0x8C;
		case 0x017D: return 0x8E;
		case 0x2018: return 0x91;
		case 0x2019: return 0x92;
		case 0x201C: return 0x93;
		case 0x201D: return 0x94;
		case 0x2022: return 0x95;
		case 0x2013: return 0x96;
		case 0x2014: return 0x97;
		case 0x02DC: return 0x98;
		case 0x2122: return 0x99;
		case 0x0161: return 0x9A;
		case 0x203A: return 0x9B;
		case 0x0153: return 0x9C;
		case 0x017E: return 0x9E;
		case 0x0178: return 0x9F;
		default: break;
	}
	// Latin-1 supplement maps through unchanged.
	if (c >= 0xA0 && c <= 0xFF) return static_cast<int>(c);
	return -1;  // not representable (CJK etc.)
}

std::string ToWinAnsi(const std::wstring& s) {
	std::string out;
	out.reserve(s.size());
	for (wchar_t c : s) {
		int a = WideToWinAnsi(c);
		if (a < 0) a = '?';
		out += static_cast<char>(a);
	}
	return out;
}

std::string PdfEscape(const std::string& s) {
	std::string out;
	for (char c : s) {
		if (c == '(' || c == ')' || c == '\\') out += '\\';
		out += c;
	}
	return out;
}

// Approximate width of a WinAnsi string in points at the given font size.
double ApproxTextWidth(const std::string& s, double fontSize) {
	double w = 0;
	for (unsigned char c : s) {
		if (c == 'W' || c == 'M' || c == 'm' || c == 'w') w += 0.82;
		else if (c == 'i' || c == 'l' || c == 'j' || c == 'I' || c == ' ' || c == '\'' ||
				 c == '.' || c == ',' || c == ':' || c == ';')
			w += 0.30;
		else if (c >= 'A' && c <= 'Z') w += 0.66;
		else w += 0.52;
	}
	return w * fontSize;
}

std::vector<std::string> WrapText(const std::wstring& text, double fontSize, double maxWidth) {
	std::string utf8 = ToWinAnsi(text);
	std::vector<std::string> lines;
	std::string current;
	size_t pos = 0;
	while (pos < utf8.size()) {
		size_t next = utf8.find(' ', pos);
		std::string word = (next == std::string::npos) ? utf8.substr(pos) : utf8.substr(pos, next - pos);
		pos = (next == std::string::npos) ? utf8.size() : next + 1;
		std::string candidate = current.empty() ? word : current + " " + word;
		if (ApproxTextWidth(candidate, fontSize) <= maxWidth || current.empty()) {
			current = candidate;
		} else {
			lines.push_back(current);
			current = word;
		}
	}
	if (!current.empty()) lines.push_back(current);
	if (lines.empty()) lines.push_back("");
	return lines;
}

struct PdfOut {
	std::string body;
	std::vector<size_t> offsets;
	int objectCount = 0;

	void BeginObject(int id) {
		objectCount = std::max(objectCount, id);
		offsets.push_back(body.size());
		char buf[32];
		snprintf(buf, sizeof(buf), "%d 0 obj\n", id);
		body += buf;
	}
	void EndObject() { body += "endobj\n"; }
};

}  // namespace

bool ExportToPdf(HWND owner, const std::vector<ApiWord>& words,
				 const std::vector<ApiLanguage>& languages, int* exported) {
	if (words.empty()) {
		MessageBoxW(owner, L"No words to export.", L"Export PDF", MB_OK | MB_ICONINFORMATION);
		return false;
	}
	std::wstring path = FileSaveDialog(
		owner, L"PDF files (*.pdf)\0*.pdf\0All files (*.*)\0*.*\0", L"pdf",
		L"Vocabulary_List.pdf");
	if (path.empty()) return false;

	const double pageW = 595.28, pageH = 841.89, margin = 50;
	const double contentW = pageW - 2 * margin;
	const double fontSize = 9.5, lineH = fontSize * 1.45;

	PdfOut pdf;
	// Collect page content streams; layout mirrors the simple list of the
	// original desktop app, grouped under language headings.
	struct Line {
		std::string text;
		double x, y;
		int font;  // 0 = regular, 1 = bold
		double size;
	};
	std::vector<std::vector<Line>> pages;
	std::vector<Line>* page = &pages.emplace_back();
	double y = pageH - margin;

	auto textOp = [&page, &y](const std::string& s, double x, int font, double size) {
		page->push_back({PdfEscape(s), x, y, font, size});
	};

	textOp(ToWinAnsi(L"Vocabulary List"), margin, 1, 16);
	y -= 24;

	// Group words by language.
	std::map<int, std::vector<const ApiWord*>> byLanguage;
	for (const ApiWord& w : words) byLanguage[w.languageId].push_back(&w);

	auto languageName = [&](int id) -> std::wstring {
		for (const ApiLanguage& l : languages)
			if (l.id == id) return l.name;
		return L"Language " + std::to_wstring(id);
	};

	for (auto& [langId, group] : byLanguage) {
		if (y < 100) {
			page = &pages.emplace_back();
			y = pageH - margin;
		}
		std::wstring header = languageName(langId) + L"  (" +
							  std::to_wstring(group.size()) +
							  (group.size() == 1 ? L" word)" : L" words)");
		textOp(ToWinAnsi(header), margin, 1, 12);
		y -= 6;
		for (const ApiWord* w : group) {
			std::vector<std::string> wordLines = WrapText(w->word, fontSize, contentW);
			std::vector<std::string> meaningLines = WrapText(w->meaning, fontSize, contentW - 14);
			size_t rowLines = wordLines.size() + meaningLines.size() + 1;
			if (y - rowLines * lineH < margin + 30) {
				page = &pages.emplace_back();
				y = pageH - margin;
			}
			for (const std::string& l : wordLines) {
				textOp(l, margin, 1, fontSize);
				y -= lineH;
			}
			for (const std::string& l : meaningLines) {
				textOp(l, margin + 14, 0, fontSize);
				y -= lineH;
			}
			y -= 4;
		}
		y -= 10;
	}

	// Assemble PDF objects: 1 Catalog, 2 Pages, 3 F1, 4 F2, then page/content pairs.
	pdf.body += "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";

	pdf.BeginObject(1);
	pdf.body += "<< /Type /Catalog /Pages 2 0 R >>\n";
	pdf.EndObject();
	pdf.BeginObject(2);
	pdf.body += "<< /Type /Pages /Kids [";
	int pageCount = static_cast<int>(pages.size());
	for (int i = 0; i < pageCount; ++i)
		pdf.body += std::to_string(5 + i * 2) + " 0 R ";
	pdf.body += "] /Count " + std::to_string(pageCount) + " >>\n";
	pdf.EndObject();
	pdf.BeginObject(3);
	pdf.body += "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>\n";
	pdf.EndObject();
	pdf.BeginObject(4);
	pdf.body += "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>\n";
	pdf.EndObject();

	for (int i = 0; i < pageCount; ++i) {
		int pageId = 5 + i * 2, contentId = pageId + 1;
		pdf.BeginObject(pageId);
		pdf.body += "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] "
					"/Resources << /Font << /F1 3 0 R /F2 4 0 R >> >> /Contents " +
					std::to_string(contentId) + " 0 R >>\n";
		pdf.EndObject();

		std::string stream;
		for (const Line& l : pages[i]) {
			char buf[128];
			snprintf(buf, sizeof(buf), "BT /F%d %.1f Tf %.2f %.2f Td (", l.font == 1 ? 2 : 1,
					 l.size, l.x, l.y);
			stream += buf;
			stream += l.text;
			stream += ") Tj ET\n";
		}
		pdf.BeginObject(contentId);
		pdf.body += "<< /Length " + std::to_string(stream.size()) + " >>\nstream\n";
		pdf.body += stream;
		pdf.body += "endstream\n";
		pdf.EndObject();
	}

	const long long xrefStart = static_cast<long long>(pdf.body.size());
	int lastObject = pdf.objectCount;
	pdf.body += "xref\n0 " + std::to_string(lastObject + 1) + "\n";
	pdf.body += "0000000000 65535 f \n";
	for (size_t off : pdf.offsets) {
		char buf[32];
		snprintf(buf, sizeof(buf), "%010lld 00000 n \n", static_cast<long long>(off));
		pdf.body += buf;
	}
	pdf.body += "trailer\n<< /Size " + std::to_string(lastObject + 1) +
				" /Root 1 0 R >>\nstartxref\n" + std::to_string(xrefStart) + "\n%%EOF\n";

	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) {
		MessageBoxW(owner, L"Could not write the file.", L"Export PDF", MB_OK | MB_ICONERROR);
		return false;
	}
	fwrite(pdf.body.data(), 1, pdf.body.size(), f);
	fclose(f);
	*exported = static_cast<int>(words.size());
	return true;
}

// --- XLSX -------------------------------------------------------------------

namespace {

uint32_t Crc32(const uint8_t* data, size_t size) {
	static uint32_t table[256];
	static bool tableReady = false;
	if (!tableReady) {
		for (uint32_t i = 0; i < 256; ++i) {
			uint32_t c = i;
			for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			table[i] = c;
		}
		tableReady = true;
	}
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	return crc ^ 0xFFFFFFFFu;
}

uint32_t PutU16(std::string* s, uint16_t v) {
	*s += static_cast<char>(v & 0xFF);
	*s += static_cast<char>((v >> 8) & 0xFF);
	return 2;
}
uint32_t PutU32(std::string* s, uint32_t v) {
	for (int i = 0; i < 4; ++i) *s += static_cast<char>((v >> (8 * i)) & 0xFF);
	return 4;
}

// Minimal ZIP writer with stored (uncompressed) entries — enough for XLSX.
void ZipAddEntry(std::string* zip, const std::string& name, const std::string& data,
				 std::vector<std::string>* central) {
	uint32_t crc = Crc32(reinterpret_cast<const uint8_t*>(data.data()), data.size());
	std::string local;
	PutU32(&local, 0x04034b50);
	PutU16(&local, 20);      // version needed
	PutU16(&local, 0);       // flags
	PutU16(&local, 0);       // method: stored
	PutU16(&local, 0);       // mod time
	PutU16(&local, 0x21);    // mod date (1980-01-01)
	PutU32(&local, crc);
	PutU32(&local, static_cast<uint32_t>(data.size()));
	PutU32(&local, static_cast<uint32_t>(data.size()));
	PutU16(&local, static_cast<uint16_t>(name.size()));
	PutU16(&local, 0);       // extra len
	local += name;
	local += data;
	*zip += local;

	std::string cd;
	PutU32(&cd, 0x02014b50);
	PutU16(&cd, 20);
	PutU16(&cd, 20);
	PutU16(&cd, 0);
	PutU16(&cd, 0);
	PutU16(&cd, 0);
	PutU16(&cd, 0x21);
	PutU32(&cd, crc);
	PutU32(&cd, static_cast<uint32_t>(data.size()));
	PutU32(&cd, static_cast<uint32_t>(data.size()));
	PutU16(&cd, static_cast<uint16_t>(name.size()));
	PutU16(&cd, 0);   // extra
	PutU16(&cd, 0);   // comment
	PutU16(&cd, 0);   // disk
	PutU16(&cd, 0);   // internal attrs
	PutU32(&cd, 0);   // external attrs
	PutU32(&cd, static_cast<uint32_t>(zip->size()));  // local header offset
	cd += name;
	central->push_back(cd);
}

std::string XmlEscape(const std::string& utf8) {
	std::string out;
	for (unsigned char c : utf8) {
		switch (c) {
			case '&': out += "&amp;"; break;
			case '<': out += "&lt;"; break;
			case '>': out += "&gt;"; break;
			case '"': out += "&quot;"; break;
			default: out += static_cast<char>(c);
		}
	}
	return out;
}

std::string CellRef(int row, int col) {
	std::string ref;
	col++;  // 1-based
	while (col > 0) {
		ref = static_cast<char>('A' + (col - 1) % 26) + ref;
		col = (col - 1) / 26;
	}
	return ref + std::to_string(row);
}

std::string InlineStrCell(const std::string& ref, const std::wstring& text) {
	return "<c r=\"" + ref + "\" t=\"inlineStr\"><is><t xml:space=\"preserve\">" +
		   XmlEscape(WideToUtf8(text)) + "</t></is></c>";
}

}  // namespace

bool ExportToXlsx(HWND owner, const std::vector<ApiWord>& words,
				  const std::vector<ApiLanguage>& languages, int* exported) {
	if (words.empty()) {
		MessageBoxW(owner, L"No words to export.", L"Export XLSX", MB_OK | MB_ICONINFORMATION);
		return false;
	}
	std::wstring path = FileSaveDialog(
		owner, L"Excel files (*.xlsx)\0*.xlsx\0All files (*.*)\0*.*\0", L"xlsx",
		L"Vocabulary_List.xlsx");
	if (path.empty()) return false;

	auto languageName = [&](int id) -> std::wstring {
		for (const ApiLanguage& l : languages)
			if (l.id == id) return l.name;
		return L"Language " + std::to_wstring(id);
	};

	std::string sheet = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
						"<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
						"<cols>"
						"<col min=\"1\" max=\"1\" width=\"24\" customWidth=\"1\"/>"
						"<col min=\"2\" max=\"2\" width=\"60\" customWidth=\"1\"/>"
						"<col min=\"3\" max=\"3\" width=\"16\" customWidth=\"1\"/>"
						"<col min=\"4\" max=\"4\" width=\"16\" customWidth=\"1\"/>"
						"</cols><sheetData>";
	int row = 1;
	auto header = [&]() {
		sheet += "<row r=\"" + std::to_string(row) + "\">";
		const wchar_t* headers[] = {L"Word", L"Meaning", L"Part of Speech", L"Language"};
		for (int c = 0; c < 4; ++c)
			sheet += "<c r=\"" + CellRef(row, c) + "\" t=\"inlineStr\"><is><t>" +
					 XmlEscape(WideToUtf8(headers[c])) + "</t></is></c>";
		sheet += "</row>";
		row++;
	};
	header();
	for (const ApiWord& w : words) {
		sheet += "<row r=\"" + std::to_string(row) + "\">";
		sheet += InlineStrCell(CellRef(row, 0), w.word);
		sheet += InlineStrCell(CellRef(row, 1), w.meaning);
		sheet += InlineStrCell(CellRef(row, 2), w.partOfSpeech);
		sheet += InlineStrCell(CellRef(row, 3), languageName(w.languageId));
		sheet += "</row>";
		row++;
	}
	sheet += "</sheetData></worksheet>";

	std::string contentTypes =
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
		"<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
		"<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
		"<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
		"<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
		"<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
		"</Types>";

	std::string rootRels =
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
		"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
		"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
		"</Relationships>";

	std::string workbook =
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
		"<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
		"xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
		"<sheets><sheet name=\"Vocabulary\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>";

	std::string workbookRels =
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
		"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
		"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
		"</Relationships>";

	std::string zip;
	std::vector<std::string> central;
	ZipAddEntry(&zip, "[Content_Types].xml", contentTypes, &central);
	ZipAddEntry(&zip, "_rels/.rels", rootRels, &central);
	ZipAddEntry(&zip, "xl/workbook.xml", workbook, &central);
	ZipAddEntry(&zip, "xl/_rels/workbook.xml.rels", workbookRels, &central);
	ZipAddEntry(&zip, "xl/worksheets/sheet1.xml", sheet, &central);

	std::string centralDir;
	for (const std::string& e : central) centralDir += e;
	size_t centralOffset = zip.size();
	zip += centralDir;
	std::string eocd;
	PutU32(&eocd, 0x06054b50);
	PutU16(&eocd, 0);
	PutU16(&eocd, 0);
	PutU16(&eocd, static_cast<uint16_t>(central.size()));
	PutU16(&eocd, static_cast<uint16_t>(central.size()));
	PutU32(&eocd, static_cast<uint32_t>(centralDir.size()));
	PutU32(&eocd, static_cast<uint32_t>(centralOffset));
	PutU16(&eocd, 0);
	zip += eocd;

	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) {
		MessageBoxW(owner, L"Could not write the file.", L"Export XLSX", MB_OK | MB_ICONERROR);
		return false;
	}
	fwrite(zip.data(), 1, zip.size(), f);
	fclose(f);
	*exported = static_cast<int>(words.size());
	return true;
}
