/*
 * SPDX-License-Identifier: MIT
 */

#include "dav_protocol.h"

#include <expat.h>

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace remote {
namespace {

// Element names arrive as "<namespace URI> <local name>" (XML_ParserCreateNS
// with ' ' as the separator). WebDAV's own elements are in "DAV:".
constexpr const char* kDav = "DAV: ";

bool is_dav(const char* name, const char* local) {
    const std::size_t prefix = std::strlen(kDav);
    return std::strncmp(name, kDav, prefix) == 0 && std::strcmp(name + prefix, local) == 0;
}

struct ParseState {
    std::vector<DavResource>* out = nullptr;
    std::vector<std::string> stack;  // open elements (full names)
    std::string text;                // character data of the innermost element
    bool in_response = false;
    std::string href;
    // Properties of the current <propstat>; kept only if its status is 200.
    DavResource props;
    bool saw_size = false;
    bool saw_dir = false;
    bool saw_modified = false;
    bool saw_quota = false;
    std::string propstat_status;
    // What the response has collected from its 200 propstats.
    DavResource resource;
    bool multistatus = false;
};

void start_element(void* data, const char* name, const char** /*attributes*/) {
    auto& state = *static_cast<ParseState*>(data);
    state.stack.emplace_back(name);
    state.text.clear();
    if (is_dav(name, "multistatus")) {
        state.multistatus = true;
    } else if (is_dav(name, "response")) {
        state.in_response = true;
        state.href.clear();
        state.resource = DavResource{};
    } else if (is_dav(name, "propstat")) {
        state.props = DavResource{};
        state.saw_size = state.saw_dir = state.saw_modified = state.saw_quota = false;
        state.propstat_status.clear();
    } else if (is_dav(name, "collection") && state.stack.size() >= 2 &&
               is_dav(state.stack[state.stack.size() - 2].c_str(), "resourcetype")) {
        state.props.is_dir = true;
        state.saw_dir = true;
    }
}

int64_t to_int(const std::string& text, bool& ok) {
    char* end = nullptr;
    const long long value = std::strtoll(text.c_str(), &end, 10);
    ok = end != text.c_str();
    return static_cast<int64_t>(value);
}

std::string trimmed(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

void end_element(void* data, const char* name) {
    auto& state = *static_cast<ParseState*>(data);
    const std::string text = trimmed(state.text);
    state.text.clear();
    if (!state.stack.empty()) {
        state.stack.pop_back();
    }
    if (!state.in_response) {
        return;
    }
    bool ok = false;
    if (is_dav(name, "href") && state.href.empty()) {
        state.href = text;
    } else if (is_dav(name, "getcontentlength")) {
        const int64_t size = to_int(text, ok);
        if (ok && size >= 0) {
            state.props.size = static_cast<uint64_t>(size);
            state.saw_size = true;
        }
    } else if (is_dav(name, "getlastmodified")) {
        state.props.modified = parse_http_date(text);
        state.saw_modified = true;
    } else if (is_dav(name, "quota-available-bytes")) {
        const int64_t quota = to_int(text, ok);
        if (ok) {
            state.props.quota_available = quota;
            state.saw_quota = true;
        }
    } else if (is_dav(name, "status") && state.stack.size() >= 1 &&
               is_dav(state.stack.back().c_str(), "propstat")) {
        state.propstat_status = text;
    } else if (is_dav(name, "propstat")) {
        // "HTTP/1.1 200 OK": keep these properties.
        if (state.propstat_status.find(" 200") != std::string::npos) {
            if (state.saw_dir) state.resource.is_dir = true;
            if (state.saw_size) state.resource.size = state.props.size;
            if (state.saw_modified) state.resource.modified = state.props.modified;
            if (state.saw_quota) state.resource.quota_available = state.props.quota_available;
        }
    } else if (is_dav(name, "response")) {
        state.in_response = false;
        if (!state.href.empty()) {
            state.resource.path = href_path(state.href);
            state.out->push_back(state.resource);
        }
    }
}

void character_data(void* data, const char* text, int length) {
    static_cast<ParseState*>(data)->text.append(text, static_cast<std::size_t>(length));
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

std::string propfind_body() {
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
           "<d:propfind xmlns:d=\"DAV:\"><d:prop>"
           "<d:resourcetype/><d:getcontentlength/><d:getlastmodified/><d:quota-available-bytes/>"
           "</d:prop></d:propfind>\n";
}

bool parse_multistatus(const std::string& xml, std::vector<DavResource>& resources, std::string& error) {
    resources.clear();
    XML_Parser parser = XML_ParserCreateNS(nullptr, ' ');
    if (!parser) {
        error = "Out of memory";
        return false;
    }
    ParseState state;
    state.out = &resources;
    XML_SetUserData(parser, &state);
    XML_SetElementHandler(parser, start_element, end_element);
    XML_SetCharacterDataHandler(parser, character_data);
    const bool parsed = XML_Parse(parser, xml.data(), static_cast<int>(xml.size()), XML_TRUE) == XML_STATUS_OK;
    if (!parsed) {
        error = std::string("The server's answer isn't valid XML (") + XML_ErrorString(XML_GetErrorCode(parser)) +
                ")";
    }
    XML_ParserFree(parser);
    if (!parsed) {
        resources.clear();
        return false;
    }
    if (!state.multistatus) {
        resources.clear();
        error = "The server's answer isn't a WebDAV listing";
        return false;
    }
    return true;
}

std::string encode_path(const std::string& path) {
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    out.reserve(path.size());
    for (const char ch : path) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~' || c == '/') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += digits[c >> 4];
            out += digits[c & 15];
        }
    }
    return out;
}

std::string decode_path(const std::string& path) {
    std::string out;
    out.reserve(path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '%' && i + 2 < path.size()) {
            const int high = hex_value(path[i + 1]);
            const int low = hex_value(path[i + 2]);
            if (high >= 0 && low >= 0) {
                out += static_cast<char>(high * 16 + low);
                i += 2;
                continue;
            }
        }
        out += path[i];
    }
    return out;
}

std::string href_path(const std::string& href) {
    std::string path = href;
    // An absolute URL: keep what follows "scheme://host".
    if (const auto scheme = path.find("://"); scheme != std::string::npos) {
        const auto slash = path.find('/', scheme + 3);
        path = slash == std::string::npos ? "/" : path.substr(slash);
    }
    path = decode_path(path);
    std::string out;
    for (const char c : path) {
        if (c == '/' && !out.empty() && out.back() == '/') {
            continue;
        }
        out += c;
    }
    if (out.empty() || out[0] != '/') {
        out.insert(out.begin(), '/');
    }
    while (out.size() > 1 && out.back() == '/') {
        out.pop_back();
    }
    return out;
}

std::string normalize_root(const std::string& path) {
    return href_path(trimmed(path));
}

int64_t parse_http_date(const std::string& text) {
    // "Mon, 30 Nov 2026 16:10:10 GMT"
    static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const auto comma = text.find(',');
    const std::string rest = trimmed(comma == std::string::npos ? text : text.substr(comma + 1));
    char month_name[4] = {};
    int day = 0, year = 0, hour = 0, minute = 0, second = 0;
    if (std::sscanf(rest.c_str(), "%d %3s %d %d:%d:%d", &day, month_name, &year, &hour, &minute, &second) != 6) {
        return 0;
    }
    int month = -1;
    for (int i = 0; i < 12; ++i) {
        if (std::strcmp(month_name, months[i]) == 0) {
            month = i;
        }
    }
    if (month < 0 || day < 1 || day > 31 || year < 1970 || hour > 23 || minute > 59 || second > 60) {
        return 0;
    }
    // Days since the epoch without timegm() (Howard Hinnant's days_from_civil).
    const int m = month + 1;
    const int64_t y = year - (m <= 2 ? 1 : 0);
    const int64_t era = y / 400;  // years here are >= 1970
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + hour * 3600 + minute * 60 + second;
}

bool split_dav_url(const std::string& url, bool& tls, std::string& host_port, std::string& path) {
    const std::string text = trimmed(url);
    std::size_t start = 0;
    bool secure = false;
    if (text.compare(0, 8, "https://") == 0) {
        secure = true;
        start = 8;
    } else if (text.compare(0, 7, "http://") == 0) {
        start = 7;
    } else {
        return false;
    }
    const auto slash = text.find('/', start);
    std::string host = text.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    // Drop "user@" if the URL carries one.
    if (const auto at = host.rfind('@'); at != std::string::npos) {
        host = host.substr(at + 1);
    }
    if (host.empty()) {
        return false;
    }
    tls = secure;
    host_port = host;
    const std::string rest = slash == std::string::npos ? "/" : text.substr(slash);
    path = normalize_root(rest);
    return true;
}

} // namespace remote
