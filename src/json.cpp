#include "json.hpp"

#include <cmath>

namespace json {

namespace {

void utf8Encode(unsigned int cp, std::string& out) {
	if (cp < 0x80) {
		out += static_cast<char>(cp);
	} else if (cp < 0x800) {
		out += static_cast<char>(0xC0 | (cp >> 6));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	} else if (cp < 0x10000) {
		out += static_cast<char>(0xE0 | (cp >> 12));
		out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	} else {
		out += static_cast<char>(0xF0 | (cp >> 18));
		out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
		out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	}
}

void skipWhitespace(const char*& p, const char* end) {
	while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
}

bool parseValue(const char*& p, const char* end, Value& out, std::string& err);

bool parseString(const char*& p, const char* end, std::string& out, std::string& err) {
	if (p >= end || *p != '"') {
		err = "expected string";
		return false;
	}
	++p;
	out.clear();
	while (p < end) {
		unsigned char c = static_cast<unsigned char>(*p);
		if (c == '"') {
			++p;
			return true;
		}
		if (c == '\\') {
			++p;
			if (p >= end) break;
			char e = *p++;
			switch (e) {
				case '"': out += '"'; break;
				case '\\': out += '\\'; break;
				case '/': out += '/'; break;
				case 'b': out += '\b'; break;
				case 'f': out += '\f'; break;
				case 'n': out += '\n'; break;
				case 'r': out += '\r'; break;
				case 't': out += '\t'; break;
				case 'u': {
					if (end - p < 4) {
						err = "bad \\u escape";
						return false;
					}
					unsigned int cp = 0;
					for (int i = 0; i < 4; ++i) {
						char h = *p++;
						cp <<= 4;
						if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
						else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
						else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
						else {
							err = "bad \\u escape";
							return false;
						}
					}
					if (cp >= 0xD800 && cp <= 0xDBFF && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
						// High surrogate: try to pair with a following low surrogate.
						unsigned int lo = 0;
						bool valid = true;
						for (int i = 0; i < 4; ++i) {
							char h = p[2 + i];
							lo <<= 4;
							if (h >= '0' && h <= '9') lo |= static_cast<unsigned int>(h - '0');
							else if (h >= 'a' && h <= 'f') lo |= static_cast<unsigned int>(h - 'a' + 10);
							else if (h >= 'A' && h <= 'F') lo |= static_cast<unsigned int>(h - 'A' + 10);
							else {
								valid = false;
								break;
							}
						}
						if (valid && lo >= 0xDC00 && lo <= 0xDFFF) {
							p += 6;
							cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
						}
					}
					utf8Encode(cp, out);
					break;
				}
				default:
					err = "bad escape";
					return false;
			}
		} else {
			out += static_cast<char>(c);
			++p;
		}
	}
	err = "unterminated string";
	return false;
}

bool parseNumber(const char*& p, const char* end, Value& out, std::string& err) {
	const char* start = p;
	if (p < end && (*p == '-' || *p == '+')) ++p;
	while (p < end && ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '-' || *p == '+'))
		++p;
	if (p == start) {
		err = "expected number";
		return false;
	}
	std::string num(start, p);
	out = Value::MakeNumber(strtod(num.c_str(), nullptr));
	return true;
}

bool parseValue(const char*& p, const char* end, Value& out, std::string& err) {
	skipWhitespace(p, end);
	if (p >= end) {
		err = "unexpected end of input";
		return false;
	}
	char c = *p;
	if (c == '{') {
		++p;
		Object obj;
		skipWhitespace(p, end);
		if (p < end && *p == '}') {
			++p;
			out = Value::MakeObject(std::move(obj));
			return true;
		}
		while (true) {
			skipWhitespace(p, end);
			std::string key;
			if (!parseString(p, end, key, err)) return false;
			skipWhitespace(p, end);
			if (p >= end || *p != ':') {
				err = "expected ':'";
				return false;
			}
			++p;
			Value value;
			if (!parseValue(p, end, value, err)) return false;
			obj[key] = std::move(value);
			skipWhitespace(p, end);
			if (p < end && *p == ',') {
				++p;
				continue;
			}
			if (p < end && *p == '}') {
				++p;
				out = Value::MakeObject(std::move(obj));
				return true;
			}
			err = "expected ',' or '}'";
			return false;
		}
	}
	if (c == '[') {
		++p;
		Array arr;
		skipWhitespace(p, end);
		if (p < end && *p == ']') {
			++p;
			out = Value::MakeArray(std::move(arr));
			return true;
		}
		while (true) {
			Value value;
			if (!parseValue(p, end, value, err)) return false;
			arr.push_back(std::move(value));
			skipWhitespace(p, end);
			if (p < end && *p == ',') {
				++p;
				continue;
			}
			if (p < end && *p == ']') {
				++p;
				out = Value::MakeArray(std::move(arr));
				return true;
			}
			err = "expected ',' or ']'";
			return false;
		}
	}
	if (c == '"') {
		std::string s;
		if (!parseString(p, end, s, err)) return false;
		out = Value::MakeString(std::move(s));
		return true;
	}
	if (c == 't' && end - p >= 4 && strncmp(p, "true", 4) == 0) {
		p += 4;
		out = Value::MakeBool(true);
		return true;
	}
	if (c == 'f' && end - p >= 5 && strncmp(p, "false", 5) == 0) {
		p += 5;
		out = Value::MakeBool(false);
		return true;
	}
	if (c == 'n' && end - p >= 4 && strncmp(p, "null", 4) == 0) {
		p += 4;
		out = Value();
		return true;
	}
	return parseNumber(p, end, out, err);
}

}  // namespace

Value parse(const std::string& text, bool* ok) {
	const char* p = text.data();
	const char* end = p + text.size();
	Value out;
	std::string err;
	bool success = parseValue(p, end, out, err);
	if (success) {
		skipWhitespace(p, end);
		if (p != end) {
			err = "trailing characters";
			success = false;
		}
	}
	if (ok) *ok = success;
	if (!success) out = Value();
	return out;
}

std::string quote(const std::string& s) {
	std::string out = "\"";
	for (unsigned char c : s) {
		switch (c) {
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\b': out += "\\b"; break;
			case '\f': out += "\\f"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (c < 0x20) {
					char buf[8];
					snprintf(buf, sizeof(buf), "\\u%04x", c);
					out += buf;
				} else {
					out += static_cast<char>(c);
				}
		}
	}
	out += "\"";
	return out;
}

}  // namespace json
