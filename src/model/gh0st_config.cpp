/*
 * SPDX-License-Identifier: MIT
 */

#include "gh0st_config.h"

#include <cstdlib>
#include <map>

namespace model {

namespace {

// Just enough JSON to read scalars as dotted keys. Returns false on text it
// can't follow.
class Reader {
public:
    explicit Reader(const std::string& text) : s_(text) {
        if (s_.compare(0, 3, "\xEF\xBB\xBF") == 0) {
            i_ = 3;  // byte order mark
        }
    }

    bool read(std::map<std::string, std::string>& out) {
        ws();
        return value("", out);
    }

private:
    void ws() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) {
            ++i_;
        }
    }

    bool string(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') {
            return false;
        }
        ++i_;
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (i_ >= s_.size()) {
                    return false;
                }
                const char e = s_[i_++];
                switch (e) {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u':
                        // Not needed for the keys we read: keep it as text.
                        if (i_ + 4 > s_.size()) {
                            return false;
                        }
                        out += "\\u" + s_.substr(i_, 4);
                        i_ += 4;
                        break;
                    default: out += e; break;
                }
            } else {
                out += c;
            }
        }
        return false;
    }

    bool value(const std::string& key, std::map<std::string, std::string>& out) {
        if (i_ >= s_.size()) {
            return false;
        }
        const char c = s_[i_];
        if (c == '{') {
            ++i_;
            ws();
            if (i_ < s_.size() && s_[i_] == '}') {
                ++i_;
                return true;
            }
            for (;;) {
                std::string name;
                ws();
                if (!string(name)) {
                    return false;
                }
                ws();
                if (i_ >= s_.size() || s_[i_] != ':') {
                    return false;
                }
                ++i_;
                ws();
                if (!value(key.empty() ? name : key + "." + name, out)) {
                    return false;
                }
                ws();
                if (i_ < s_.size() && s_[i_] == ',') {
                    ++i_;
                    continue;
                }
                if (i_ < s_.size() && s_[i_] == '}') {
                    ++i_;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            // Arrays hold nothing we read: skip them.
            ++i_;
            ws();
            if (i_ < s_.size() && s_[i_] == ']') {
                ++i_;
                return true;
            }
            std::map<std::string, std::string> ignored;
            for (;;) {
                ws();
                if (!value("", ignored)) {
                    return false;
                }
                ws();
                if (i_ < s_.size() && s_[i_] == ',') {
                    ++i_;
                    continue;
                }
                if (i_ < s_.size() && s_[i_] == ']') {
                    ++i_;
                    return true;
                }
                return false;
            }
        }
        if (c == '"') {
            std::string text;
            if (!string(text)) {
                return false;
            }
            out[key] = text;
            return true;
        }
        // true, false, null or a number.
        const std::size_t start = i_;
        while (i_ < s_.size() && s_[i_] != ',' && s_[i_] != '}' && s_[i_] != ']' && s_[i_] != ' ' &&
               s_[i_] != '\t' && s_[i_] != '\n' && s_[i_] != '\r') {
            ++i_;
        }
        if (i_ == start) {
            return false;
        }
        out[key] = s_.substr(start, i_ - start);
        return true;
    }

    const std::string& s_;
    std::size_t i_ = 0;
};

} // namespace

std::string device_config_path() {
    const char* home = std::getenv("HOME");
    return std::string(home && *home ? home : "") + "/.config/cardputerzero/config.json";
}

bool gh0st_sounds_on(const std::string& json) {
    std::map<std::string, std::string> values;
    if (!Reader(json).read(values)) {
        return true;  // a broken file counts as empty, as Gh0st reads it
    }
    const auto it = values.find("gh0st.sounds");
    if (it == values.end()) {
        return true;
    }
    const std::string& v = it->second;
    return !(v == "false" || v == "0" || v == "off");
}

} // namespace model
