#include "narsil/track_lookup.h"

#include <cJSON.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <utility>

namespace track {

namespace {

using U32 = std::u32string;

constexpr char32_t kReplacement = 0xFFFD;

// ---- UTF-8 -----------------------------------------------------------------------------------

U32 Decode(std::string_view s) {
    U32 out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back(c);
            i++;
            continue;
        }
        size_t len = c >= 0xF0 ? (c <= 0xF4 ? 4 : 0) : c >= 0xE0 ? 3 : c >= 0xC2 ? 2 : 0;
        char32_t code = len == 0 ? 0 : c & (0x7F >> len);
        bool ok = len != 0 && i + len <= s.size();
        for (size_t k = 1; ok && k < len; k++) {
            unsigned char next = static_cast<unsigned char>(s[i + k]);
            ok = (next & 0xC0) == 0x80;
            code = (code << 6) | (next & 0x3F);
        }
        ok = ok && !(len == 3 && (code < 0x800 || (code >= 0xD800 && code <= 0xDFFF))) &&
             !(len == 4 && (code < 0x10000 || code > 0x10FFFF));
        if (ok) {
            out.push_back(code);
            i += len;
        } else {
            out.push_back(kReplacement);
            i++;
        }
    }
    return out;
}

void Append(std::string& out, char32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18)));
        out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

std::string Encode(const U32& text) {
    std::string out;
    for (char32_t c : text) {
        Append(out, c);
    }
    return out;
}

// ---- Character classes, as Python's str.isspace, \w and str.isprintable see them ----------------

bool IsSpace(char32_t c) {
    return (c >= 9 && c <= 13) || (c >= 0x1C && c <= 0x20) || c == 0x85 || c == 0xA0 ||
           c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 ||
           c == 0x202F || c == 0x205F || c == 0x3000;
}

// Letters and digits of any script; only the punctuation and symbol blocks that titles use are
// listed as not being word characters.
bool IsWord(char32_t c) {
    if (c < 0x80) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               c == '_';
    }
    if (c < 0xC0) {
        return c == 0xAA || c == 0xB2 || c == 0xB3 || c == 0xB5 || c == 0xB9 || c == 0xBA ||
               (c >= 0xBC && c <= 0xBE);
    }
    return !(c == 0xD7 || c == 0xF7 || (c >= 0x2000 && c <= 0x206F) ||
             (c >= 0x2190 && c <= 0x2BFF) || (c >= 0x3000 && c <= 0x303F && c != 0x3005) ||
             (c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) || c == 0xFFFD);
}

char32_t Lower(char32_t c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) {
        return c + 32;
    }
    return c;
}

// The characters Python's str.isprintable refuses that lyrics carry: controls, format
// characters, private use and the spaces other than " ".
bool IsPrintable(char32_t c) {
    return !(c < 0x20 || (c >= 0x7F && c <= 0xA0) || c == 0xAD || (c >= 0x600 && c <= 0x605) ||
             c == 0x61C || c == 0x6DD || c == 0x70F || c == 0x1680 || c == 0x180E ||
             (c >= 0x2000 && c <= 0x200F) || (c >= 0x2028 && c <= 0x202F) ||
             (c >= 0x205F && c <= 0x206F) || c == 0x3000 || (c >= 0xE000 && c <= 0xF8FF) ||
             c == 0xFEFF || (c >= 0xFFF9 && c <= 0xFFFB) || c == 0xFFFE || c == 0xFFFF);
}

U32 Trim(const U32& text) {
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && IsSpace(text[begin])) {
        begin++;
    }
    while (end > begin && IsSpace(text[end - 1])) {
        end--;
    }
    return text.substr(begin, end - begin);
}

bool EqualsIgnoreCase(const U32& text, size_t from, std::string_view word) {
    if (from + word.size() > text.size()) {
        return false;
    }
    for (size_t i = 0; i < word.size(); i++) {
        if (Lower(text[from + i]) != static_cast<char32_t>(word[i])) {
            return false;
        }
    }
    return true;
}

// ---- Title cleanup ----------------------------------------------------------------------------

constexpr std::string_view kNoiseWords[] = {"official",
                                            "oficial",
                                            "video",
                                            "v\xC3\xAD"
                                            "deo",
                                            "videoclip",
                                            "audio",
                                            "lyric",
                                            "lyrics",
                                            "letra",
                                            "visualizer",
                                            "visualiser",
                                            "remaster",
                                            "remastered",
                                            "4k",
                                            "hd",
                                            "hq",
                                            "mv",
                                            "m/v",
                                            "feat",
                                            "ft",
                                            "with",
                                            "con"};

bool IsOpening(char32_t c) { return c == '(' || c == '[' || c == '{' || c == 0x3010; }
bool IsClosing(char32_t c) { return c == ')' || c == ']' || c == '}' || c == 0x3011; }

// True when a word of the bracketed text is one of the noise words ("Official", "Lyrics"...).
bool IsNoise(const U32& segment) {
    U32 word;
    auto flush = [&word]() {
        if (word.empty()) {
            return false;
        }
        std::string text = Encode(word);
        word.clear();
        return std::find(std::begin(kNoiseWords), std::end(kNoiseWords), text) !=
               std::end(kNoiseWords);
    };
    for (char32_t c : segment) {
        if (IsWord(c) || c == '/') {
            word.push_back(Lower(c));
        } else if (flush()) {
            return true;
        }
    }
    return flush();
}

// A bracketed segment with a noise word becomes a space; any other stays as it is.
U32 StripNoiseBrackets(const U32& text) {
    U32 out;
    size_t i = 0;
    while (i < text.size()) {
        if (IsOpening(text[i])) {
            size_t close = i + 1;
            while (close < text.size() && !IsClosing(text[close])) {
                close++;
            }
            if (close < text.size()) {
                if (IsNoise(text.substr(i + 1, close - i - 1))) {
                    out.push_back(' ');
                } else {
                    out.append(text, i, close - i + 1);
                }
                i = close + 1;
                continue;
            }
        }
        out.push_back(text[i++]);
    }
    return out;
}

bool IsEdgeMark(char32_t c) {
    return c == ' ' || c == '-' || c == 0x2013 || c == 0x2014 || c == '|' || c == '~' || c == ':' ||
           c == '"' || c == '\'';
}

// Hashtags dropped, spaces collapsed, separators and quotes trimmed from the ends.
U32 Tidy(const U32& text) {
    U32 plain;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '#' && i + 1 < text.size() && !IsSpace(text[i + 1])) {
            while (i + 1 < text.size() && !IsSpace(text[i + 1])) {
                i++;
            }
            continue;
        }
        plain.push_back(text[i]);
    }
    U32 collapsed;
    for (char32_t c : plain) {
        if (!IsSpace(c)) {
            collapsed.push_back(c);
        } else if (collapsed.empty() || collapsed.back() != ' ') {
            collapsed.push_back(' ');
        }
    }
    size_t begin = 0;
    size_t end = collapsed.size();
    while (begin < end && IsEdgeMark(collapsed[begin])) {
        begin++;
    }
    while (end > begin && IsEdgeMark(collapsed[end - 1])) {
        end--;
    }
    return Trim(collapsed.substr(begin, end - begin));
}

bool IsSeparatorMark(char32_t c) {
    return c == '-' || c == 0x2013 || c == 0x2014 || c == '~' || c == '|';
}

// The first " - " (any of - – — ~ |, between spaces): [begin, end) of the spaces and the mark.
std::optional<std::pair<size_t, size_t>> FindSeparator(const U32& text) {
    size_t i = 0;
    while (i < text.size()) {
        if (!IsSpace(text[i])) {
            i++;
            continue;
        }
        size_t mark = i;
        while (mark < text.size() && IsSpace(text[mark])) {
            mark++;
        }
        if (mark + 1 < text.size() && IsSeparatorMark(text[mark]) && IsSpace(text[mark + 1])) {
            size_t end = mark + 1;
            while (end < text.size() && IsSpace(text[end])) {
                end++;
            }
            return std::make_pair(i, end);
        }
        i = mark;
    }
    return std::nullopt;
}

// " feat. X", " ft X", " featuring X" and " with X" to the end are dropped.
U32 RemoveFeaturing(const U32& text) {
    struct Word {
        std::string_view text;
        bool dot;
    };
    static constexpr Word kWords[] = {
        {"feat", true}, {"ft", true}, {"featuring", false}, {"with", false}};
    for (size_t i = 0; i < text.size(); i++) {
        if (!IsSpace(text[i])) {
            continue;
        }
        size_t word = i;
        while (word < text.size() && IsSpace(text[word])) {
            word++;
        }
        for (const Word& candidate : kWords) {
            if (!EqualsIgnoreCase(text, word, candidate.text)) {
                continue;
            }
            size_t after = word + candidate.text.size();
            if (candidate.dot && after < text.size() && text[after] == '.') {
                after++;
            }
            if (after < text.size() && IsSpace(text[after])) {
                return text.substr(0, i);
            }
        }
        i = word;
    }
    return text;
}

// "X - Topic", "XVEVO", "X Official" and the like at the end of a channel name are dropped.
U32 StripChannelNoise(const U32& channel) {
    for (size_t i = 0; i < channel.size(); i++) {
        size_t j = i;
        while (j < channel.size() && IsSpace(channel[j])) {
            j++;
        }
        bool spaced = j > i;
        bool match = false;
        if (j < channel.size() && channel[j] == '-') {
            size_t topic = j + 1;
            while (topic < channel.size() && IsSpace(channel[topic])) {
                topic++;
            }
            match = EqualsIgnoreCase(channel, topic, "topic") && topic + 5 == channel.size();
        }
        match = match || (EqualsIgnoreCase(channel, i, "vevo") && i + 4 == channel.size());
        for (std::string_view word : {"official", "oficial", "music"}) {
            match = match || (spaced && EqualsIgnoreCase(channel, j, word) &&
                              j + word.size() == channel.size());
        }
        if (match) {
            return channel.substr(0, i);
        }
    }
    return channel;
}

// ---- LRC ----------------------------------------------------------------------------------------

// The lines of Python's str.splitlines.
std::vector<std::string_view> SplitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    size_t start = 0;
    size_t i = 0;
    while (i < text.size()) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        size_t length = 0;
        if (c == '\r') {
            length = i + 1 < text.size() && text[i + 1] == '\n' ? 2 : 1;
        } else if (c == '\n' || c == 0x0B || c == 0x0C || (c >= 0x1C && c <= 0x1E)) {
            length = 1;
        } else if (c == 0xC2 && i + 1 < text.size() &&
                   static_cast<unsigned char>(text[i + 1]) == 0x85) {
            length = 2;
        } else if (c == 0xE2 && i + 2 < text.size() &&
                   static_cast<unsigned char>(text[i + 1]) == 0x80 &&
                   (static_cast<unsigned char>(text[i + 2]) == 0xA8 ||
                    static_cast<unsigned char>(text[i + 2]) == 0xA9)) {
            length = 3;
        }
        if (length == 0) {
            i++;
            continue;
        }
        lines.push_back(text.substr(start, i - start));
        i += length;
        start = i;
    }
    if (start < text.size()) {
        lines.push_back(text.substr(start));
    }
    return lines;
}

bool IsDigit(char32_t c) { return c >= '0' && c <= '9'; }

// The number of digits at `at`, up to `most`, followed by anything; 0 when there are none or more
// than `most` of them.
size_t DigitRun(const U32& text, size_t at, size_t most) {
    size_t length = 0;
    while (at + length < text.size() && IsDigit(text[at + length])) {
        length++;
    }
    return length >= 1 && length <= most ? length : 0;
}

int64_t Number(const U32& text, size_t at, size_t length) {
    int64_t value = 0;
    for (size_t i = 0; i < length; i++) {
        value = value * 10 + static_cast<int64_t>(text[at + i] - '0');
    }
    return value;
}

// "[mm:ss]", "[mm:ss.xx]" or "[mm:ss:xx]" at the start: its milliseconds and its length.
std::optional<std::pair<int64_t, size_t>> ReadStamp(const U32& text) {
    if (text.empty() || text[0] != '[') {
        return std::nullopt;
    }
    size_t at = 1;
    size_t minutes = DigitRun(text, at, 3);
    if (minutes == 0 || at + minutes >= text.size() || text[at + minutes] != ':') {
        return std::nullopt;
    }
    int64_t minute_value = Number(text, at, minutes);
    at += minutes + 1;
    size_t seconds = DigitRun(text, at, 2);
    if (seconds == 0 || at + seconds >= text.size()) {
        return std::nullopt;
    }
    int64_t second_value = Number(text, at, seconds);
    at += seconds;
    int64_t fraction_ms = 0;
    if (text[at] == '.' || text[at] == ':') {
        size_t fraction = DigitRun(text, at + 1, 3);
        if (fraction == 0 || at + 1 + fraction >= text.size()) {
            return std::nullopt;
        }
        fraction_ms = Number(text, at + 1, fraction);
        for (size_t i = fraction; i < 3; i++) {
            fraction_ms *= 10;
        }
        at += 1 + fraction;
    }
    if (text[at] != ']') {
        return std::nullopt;
    }
    return std::make_pair((minute_value * 60 + second_value) * 1000 + fraction_ms, at + 1);
}

// "[offset: +500]" (any case): the offset in milliseconds.
std::optional<int64_t> ReadOffset(const U32& text) {
    if (!EqualsIgnoreCase(text, 0, "[offset:")) {
        return std::nullopt;
    }
    size_t at = 8;
    while (at < text.size() && IsSpace(text[at])) {
        at++;
    }
    bool negative = at < text.size() && text[at] == '-';
    if (at < text.size() && (text[at] == '-' || text[at] == '+')) {
        at++;
    }
    size_t digits = 0;
    int64_t value = 0;
    while (at + digits < text.size() && IsDigit(text[at + digits])) {
        value = std::min<int64_t>(value * 10 + (text[at + digits] - '0'), int64_t{1} << 40);
        digits++;
    }
    at += digits;
    while (at < text.size() && IsSpace(text[at])) {
        at++;
    }
    if (digits == 0 || at + 1 != text.size() || text[at] != ']') {
        return std::nullopt;
    }
    return negative ? -value : value;
}

// ---- Choosing a version
// ---------------------------------------------------------------------------

size_t PickVersion(const std::vector<Entry>& entries, const std::vector<size_t>& near) {
    std::vector<std::optional<int64_t>> starts;
    for (size_t index : near) {
        starts.push_back(FirstLineMs(entries[index].lrc));
    }
    size_t best = 0;
    size_t best_agreeing = 0;
    for (size_t i = 0; i < near.size(); i++) {
        size_t agreeing = 0;
        if (starts[i]) {
            for (const auto& other : starts) {
                if (other && std::llabs(*other - *starts[i]) <= kFirstLineSpreadMs) {
                    agreeing++;
                }
            }
        }
        if (agreeing > best_agreeing) {
            best = i;
            best_agreeing = agreeing;
        }
    }
    return near[best];
}

// ---- JSON
// ---------------------------------------------------------------------------------------------

struct Tree {
    explicit Tree(cJSON* json) : json(json) {}
    ~Tree() { cJSON_Delete(json); }
    Tree(const Tree&) = delete;
    Tree& operator=(const Tree&) = delete;
    cJSON* json;
};

// The end of the object that starts at `begin` ('{'), or npos when it never closes.
size_t ObjectEnd(std::string_view json, size_t begin) {
    int depth = 0;
    bool in_string = false;
    for (size_t i = begin; i < json.size(); i++) {
        char c = json[i];
        if (in_string) {
            if (c == '\\') {
                i++;
            } else if (c == '"') {
                in_string = false;
            }
        } else if (c == '"') {
            in_string = true;
        } else if (c == '{') {
            depth++;
        } else if (c == '}' && --depth == 0) {
            return i + 1;
        }
    }
    return std::string_view::npos;
}

bool IsJsonSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// Reads one version out of an object; false when the object is not JSON.
bool AddEntry(std::string_view object, double near_duration, std::vector<Entry>* entries) {
    Tree tree(cJSON_ParseWithLength(object.data(), object.size()));
    if (tree.json == nullptr) {
        return false;
    }
    const cJSON* synced = cJSON_GetObjectItemCaseSensitive(tree.json, "syncedLyrics");
    const cJSON* duration = cJSON_GetObjectItemCaseSensitive(tree.json, "duration");
    const cJSON* id = cJSON_GetObjectItemCaseSensitive(tree.json, "id");
    if (cJSON_IsString(synced) && synced->valuestring != nullptr &&
        synced->valuestring[0] != '\0' && cJSON_IsNumber(duration) &&
        (near_duration < 0 || std::fabs(duration->valuedouble - near_duration) <= kLooseSeconds)) {
        entries->push_back(Entry{cJSON_IsNumber(id) ? static_cast<int64_t>(id->valuedouble) : -1,
                                 duration->valuedouble, synced->valuestring});
    }
    return true;
}

}  // namespace

Query CleanTitle(std::string_view title, std::string_view channel) {
    U32 text = StripNoiseBrackets(Decode(title));
    U32 artist;
    U32 name;
    bool split = false;
    if (auto separator = FindSeparator(text)) {
        U32 before = text.substr(0, separator->first);
        U32 after = text.substr(separator->second);
        if (!Tidy(before).empty() && !Tidy(after).empty()) {
            split = true;
            artist = before;
            auto next = FindSeparator(after);
            name = next ? after.substr(0, next->first) : after;
        }
    }
    if (!split) {
        artist = Trim(StripChannelNoise(Decode(channel)));
        name = text;
    }
    return Query{Encode(Tidy(RemoveFeaturing(Tidy(artist)))),
                 Encode(Tidy(RemoveFeaturing(Tidy(name))))};
}

std::optional<Title> ParseOembed(std::string_view json) {
    Tree tree(cJSON_ParseWithLength(json.data(), json.size()));
    if (tree.json == nullptr) {
        return std::nullopt;
    }
    const cJSON* title = cJSON_GetObjectItemCaseSensitive(tree.json, "title");
    const cJSON* author = cJSON_GetObjectItemCaseSensitive(tree.json, "author_name");
    if (!cJSON_IsString(title) || title->valuestring == nullptr) {
        return std::nullopt;
    }
    return Title{title->valuestring, cJSON_IsString(author) && author->valuestring != nullptr
                                         ? author->valuestring
                                         : ""};
}

std::vector<Entry> ParseEntries(std::string_view json, double near_duration) {
    std::vector<Entry> entries;
    size_t i = 0;
    while (i < json.size() && IsJsonSpace(json[i])) {
        i++;
    }
    if (i == json.size()) {
        return {};
    }
    if (json[i] != '[') {
        return AddEntry(json.substr(i), near_duration, &entries) ? entries : std::vector<Entry>{};
    }
    i++;
    while (true) {
        while (i < json.size() && (IsJsonSpace(json[i]) || json[i] == ',')) {
            i++;
        }
        if (i == json.size() || (json[i] != ']' && json[i] != '{')) {
            return {};
        }
        if (json[i] == ']') {
            return entries;
        }
        size_t end = ObjectEnd(json, i);
        if (end == std::string_view::npos ||
            !AddEntry(json.substr(i, end - i), near_duration, &entries)) {
            return {};
        }
        i = end;
    }
}

void MergeEntries(std::vector<Entry>& into, std::vector<Entry> more) {
    for (Entry& entry : more) {
        bool known = std::any_of(into.begin(), into.end(),
                                 [&entry](const Entry& other) { return other.id == entry.id; });
        if (!known) {
            into.push_back(std::move(entry));
        }
    }
}

bool HasMatch(const std::vector<Entry>& entries, double duration) {
    return std::any_of(entries.begin(), entries.end(), [duration](const Entry& entry) {
        return std::fabs(entry.duration - duration) <= kMatchSeconds;
    });
}

std::vector<RawLine> ParseLrc(std::string_view lrc) {
    std::vector<RawLine> lines;
    int64_t offset = 0;
    for (std::string_view row : SplitLines(lrc)) {
        U32 text = Trim(Decode(row));
        if (auto value = ReadOffset(text)) {
            offset = *value;
            continue;
        }
        std::vector<int64_t> stamps;
        while (auto stamp = ReadStamp(text)) {
            if (stamps.size() < kMaxStampsPerRow) {
                stamps.push_back(stamp->first);
            }
            text = Trim(text.substr(stamp->second));
        }
        std::string line = Encode(text);
        for (int64_t stamp : stamps) {
            if (lines.size() == kMaxRawLines) {
                break;
            }
            lines.push_back(RawLine{stamp, line});
        }
        if (lines.size() == kMaxRawLines) {
            break;
        }
    }
    for (RawLine& line : lines) {
        line.ms = std::max<int64_t>(0, line.ms - offset);
    }
    std::stable_sort(lines.begin(), lines.end(),
                     [](const RawLine& a, const RawLine& b) { return a.ms < b.ms; });
    return lines;
}

std::string CleanLine(std::string_view text) {
    U32 plain;
    for (char32_t c : Decode(text)) {
        switch (c) {
            case 0x2019:
            case 0x2018:
            case 0xB4:
                plain.push_back('\'');
                break;
            case 0x201C:
            case 0x201D:
                plain.push_back('"');
                break;
            case 0x2013:
            case 0x2014:
                plain.push_back('-');
                break;
            case 0x2026:
                plain.append(U"...");
                break;
            default:
                plain.push_back(IsPrintable(c) ? c : U' ');
        }
    }
    U32 collapsed;
    for (char32_t c : plain) {
        if (!IsSpace(c)) {
            collapsed.push_back(c);
        } else if (!collapsed.empty() && collapsed.back() != ' ') {
            collapsed.push_back(' ');
        }
    }
    while (!collapsed.empty() && collapsed.back() == ' ') {
        collapsed.pop_back();
    }
    std::string out;
    for (char32_t c : collapsed) {
        std::string piece;
        Append(piece, c);
        if (out.size() + piece.size() > lyrics::kMaxText) {
            while (!out.empty() && out.back() == ' ') {
                out.pop_back();
            }
            break;
        }
        out += piece;
    }
    return out;
}

std::vector<lyrics::Line> Compact(const std::vector<RawLine>& lines) {
    std::vector<lyrics::Line> out;
    size_t size = 0;
    for (size_t i = 0; i < std::min(lines.size(), lyrics::kMaxLines); i++) {
        std::string text = CleanLine(lines[i].text);
        if (!out.empty() && out.back().text == text) {
            continue;
        }
        size_t row = std::to_string(lines[i].ms).size() + 1 + text.size() + 1;
        if (size + row > lyrics::kMaxPayload) {
            break;
        }
        if (lines[i].ms > lyrics::kMaxMs) {
            return {};
        }
        size += row;
        out.push_back(lyrics::Line{static_cast<uint32_t>(lines[i].ms), std::move(text)});
    }
    return out;
}

std::vector<lyrics::Line> LinesFromLrc(std::string_view lrc) { return Compact(ParseLrc(lrc)); }

std::optional<int64_t> FirstLineMs(std::string_view lrc) {
    for (const RawLine& line : ParseLrc(lrc)) {
        if (!line.text.empty()) {
            return line.ms;
        }
    }
    return std::nullopt;
}

std::optional<size_t> ChooseEntry(const std::vector<Entry>& entries, double duration) {
    for (double limit : {kMatchSeconds, kLooseSeconds}) {
        std::vector<size_t> near;
        for (size_t i = 0; i < entries.size(); i++) {
            if (std::fabs(entries[i].duration - duration) <= limit) {
                near.push_back(i);
            }
        }
        if (!near.empty()) {
            return PickVersion(entries, near);
        }
    }
    return std::nullopt;
}

std::string UrlEncode(std::string_view text) {
    static constexpr char kDigits[] = "0123456789ABCDEF";
    std::string out;
    for (char raw : text) {
        unsigned char c = static_cast<unsigned char>(raw);
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            c == '-' || c == '.' || c == '_' || c == '~') {
            out.push_back(raw);
        } else {
            out.push_back('%');
            out.push_back(kDigits[c >> 4]);
            out.push_back(kDigits[c & 0x0F]);
        }
    }
    return out;
}

std::string OembedUrl(std::string_view video_id) {
    return "https://www.youtube.com/oembed?url=" +
           UrlEncode("https://www.youtube.com/watch?v=" + std::string(video_id)) + "&format=json";
}

std::string LrclibGetUrl(std::string_view artist, std::string_view track, double duration) {
    return "https://lrclib.net/api/get?artist_name=" + UrlEncode(artist) +
           "&track_name=" + UrlEncode(track) + "&duration=" + std::to_string(std::lrint(duration));
}

std::string LrclibSearchUrl(std::string_view artist, std::string_view track) {
    std::string url = "https://lrclib.net/api/search?track_name=" + UrlEncode(track);
    if (!artist.empty()) {
        url += "&artist_name=" + UrlEncode(artist);
    }
    return url;
}

Move ClassifyMove(Source source, std::string_view video_id, std::string_view followed_id,
                  bool polled, double current_s, bool song_pending) {
    if (video_id.empty()) {
        return source == Source::kNowPlaying && !song_pending ? Move::kMaybeClosed : Move::kNone;
    }
    if (video_id == followed_id || song_pending) {
        return Move::kNone;
    }
    if (source == Source::kPlaylist || polled || current_s < 1.0) {
        return Move::kNewVideo;
    }
    return Move::kNone;
}

bool AppOpen(std::string_view dial_state, bool has_screen) {
    return has_screen && dial_state != "stopped";
}

bool ClosedCheckDue(bool open_since_last_video) { return !open_since_last_video; }

bool EventsSessionLost(int status) {
    return status == -1 || status == 400 || status == 401 || status == 404 || status == 410;
}

bool AskSessionLost(int status) { return status == 400 || status == 401; }

int RejoinDelayMs(int attempt) {
    static constexpr int kDelaysMs[] = {2000, 4000, 8000, 16000, 30000, 30000};
    constexpr int kAttempts = static_cast<int>(sizeof(kDelaysMs) / sizeof(kDelaysMs[0]));
    return attempt >= 0 && attempt < kAttempts ? kDelaysMs[attempt] : -1;
}

int FirstCommandOfs(bool cast) { return cast ? 1 : 0; }

bool ShowsScreen(std::string_view event_name) {
    return event_name == "nowPlaying" || event_name == "onStateChange";
}

bool RejoinBudget::Take(int64_t now_ms) {
    if (song_ >= kPerSong) {
        return false;
    }
    // Once full, next_ is the oldest rejoin of the last kPerHour.
    if (count_ == kPerHour && now_ms - sent_ms_[next_] < kHourMs) {
        return false;
    }
    sent_ms_[next_] = now_ms;
    next_ = (next_ + 1) % kPerHour;
    if (count_ < kPerHour) {
        count_++;
    }
    song_++;
    return true;
}

}  // namespace track
