// Minimal JSON parser/serializer (UTF-8) covering the shapes returned by the
// znotes REST API. No external dependencies.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace json {

class Value;
using Object = std::map<std::string, Value>;
using Array = std::vector<Value>;

class Value {
public:
	enum class Type { Null, Bool, Number, String, Array, Object };

	Value() : type_(Type::Null) {}

	static Value MakeString(std::string s) {
		Value v;
		v.type_ = Type::String;
		v.str_ = std::move(s);
		return v;
	}
	static Value MakeNumber(double d) {
		Value v;
		v.type_ = Type::Number;
		v.num_ = d;
		return v;
	}
	static Value MakeBool(bool b) {
		Value v;
		v.type_ = Type::Bool;
		v.bool_ = b;
		return v;
	}
	static Value MakeArray(Array a) {
		Value v;
		v.type_ = Type::Array;
		v.arr_ = std::move(a);
		return v;
	}
	static Value MakeObject(Object o) {
		Value v;
		v.type_ = Type::Object;
		v.obj_ = std::move(o);
		return v;
	}

	Type type() const { return type_; }
	bool isNull() const { return type_ == Type::Null; }
	bool isString() const { return type_ == Type::String; }
	bool isNumber() const { return type_ == Type::Number; }
	bool isArray() const { return type_ == Type::Array; }
	bool isObject() const { return type_ == Type::Object; }

	const std::string& asString() const { return str_; }
	double asNumber() const { return num_; }
	bool asBool() const { return bool_; }
	const Array& asArray() const { return arr_; }
	const Object& asObject() const { return obj_; }

	// Object member lookup; returns nullptr when missing or not an object.
	const Value* find(const std::string& key) const {
		if (type_ != Type::Object) return nullptr;
		auto it = obj_.find(key);
		return it == obj_.end() ? nullptr : &it->second;
	}

	std::string dump() const;

private:
	Type type_;
	std::string str_;
	double num_ = 0.0;
	bool bool_ = false;
	Array arr_;
	Object obj_;
};

// Parses UTF-8 JSON text. On failure sets *ok=false (when provided).
Value parse(const std::string& text, bool* ok = nullptr);

// Escapes and quotes a UTF-8 string, e.g. a"b -> "a\"b".
std::string quote(const std::string& s);

inline std::string Value::dump() const {
	switch (type_) {
		case Type::Null: return "null";
		case Type::Bool: return bool_ ? "true" : "false";
		case Type::Number: {
			char buf[32];
			if (num_ == static_cast<long long>(num_))
				snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(num_));
			else
				snprintf(buf, sizeof(buf), "%g", num_);
			return buf;
		}
		case Type::String: return quote(str_);
		case Type::Array: {
			std::string out = "[";
			for (size_t i = 0; i < arr_.size(); ++i) {
				if (i) out += ",";
				out += arr_[i].dump();
			}
			return out + "]";
		}
		case Type::Object: {
			std::string out = "{";
			for (auto it = obj_.begin(); it != obj_.end(); ++it) {
				if (it != obj_.begin()) out += ",";
				out += quote(it->first) + ":" + it->second.dump();
			}
			return out + "}";
		}
	}
	return "null";
}

}  // namespace json
