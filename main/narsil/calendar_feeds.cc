#include "narsil/calendar_feeds.h"

namespace calendar_feeds {

namespace {

constexpr const char* kPrefix = "CALENDAR";
constexpr int64_t kDay = 24 * 60 * 60;

std::string Trim(const std::string& text) {
    size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos) {
        return "";
    }
    return text.substr(first, text.find_last_not_of(' ') - first + 1);
}

// The next space-separated word of `text` from `*position`, which moves past it.
std::string NextWord(const std::string& text, size_t* position) {
    size_t start = text.find_first_not_of(' ', *position);
    if (start == std::string::npos) {
        *position = text.size();
        return "";
    }
    size_t end = text.find(' ', start);
    if (end == std::string::npos) {
        end = text.size();
    }
    *position = end;
    return text.substr(start, end - start);
}

Command Invalid(const char* error) {
    Command command;
    command.kind = CommandKind::kInvalid;
    command.error = error;
    return command;
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

int64_t DaysFromCivil(int64_t year, int month, int day) {
    year -= month <= 2;
    int64_t era = (year >= 0 ? year : year - 399) / 400;
    int64_t year_of_era = year - era * 400;
    int64_t day_of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int64_t day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

}  // namespace

bool ValidUrl(const std::string& url) {
    const std::string scheme = "https://";
    if (url.size() > kMaxUrl || url.compare(0, scheme.size(), scheme) != 0) {
        return false;
    }
    for (char c : url) {
        if (c <= ' ' || c > '~') {
            return false;
        }
    }
    // A plain host and a path: no user, password or port, which the HTTP client
    // would otherwise log when it splits the address.
    size_t slash = url.find('/', scheme.size());
    if (slash == std::string::npos || slash == scheme.size()) {
        return false;
    }
    for (size_t i = scheme.size(); i < slash; i++) {
        char c = url[i];
        bool host = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                    c == '.' || c == '-';
        if (!host) {
            return false;
        }
    }
    return true;
}

bool ParseColor(const std::string& text, uint32_t* color) {
    if (text.size() != 7 || text[0] != '#') {
        return false;
    }
    uint32_t value = 0;
    for (size_t i = 1; i < text.size(); i++) {
        int digit = HexDigit(text[i]);
        if (digit < 0) {
            return false;
        }
        value = value << 4 | static_cast<uint32_t>(digit);
    }
    *color = value;
    return true;
}

bool ValidName(const std::string& name) {
    if (name.empty() || name.size() > kMaxName) {
        return false;
    }
    for (char c : name) {
        if (static_cast<unsigned char>(c) < ' ' || c == 0x7F) {
            return false;
        }
    }
    return true;
}

Command ParseCommand(const std::string& line) {
    size_t position = 0;
    if (NextWord(line, &position) != kPrefix || line.compare(0, 8, kPrefix) != 0) {
        return Command{};
    }
    std::string slot_word = NextWord(line, &position);
    if (slot_word == "?" && Trim(line.substr(position)).empty()) {
        Command command;
        command.kind = CommandKind::kQuery;
        return command;
    }
    if (slot_word.size() != 1 || slot_word[0] < '1' || slot_word[0] > '0' + kMaxCalendars) {
        return Invalid("the slot must be 1, 2 or 3");
    }
    int slot = slot_word[0] - '0';

    std::string color_word = NextWord(line, &position);
    if (color_word == "-" && Trim(line.substr(position)).empty()) {
        Command command;
        command.kind = CommandKind::kErase;
        command.slot = slot;
        return command;
    }
    uint32_t color = 0;
    if (!ParseColor(color_word, &color)) {
        return Invalid("the color must be #RRGGBB");
    }
    std::string url = NextWord(line, &position);
    if (!ValidUrl(url)) {
        return Invalid(
            "the address must be an https address with a plain host and a path, of at most 512 "
            "characters");
    }
    std::string name = Trim(line.substr(position));
    if (!ValidName(name)) {
        return Invalid("the name must have 1 to 32 bytes and no control characters");
    }

    Command command;
    command.kind = CommandKind::kSet;
    command.slot = slot;
    command.calendar = Calendar{name, color, url};
    return command;
}

void MonthWindow(int year, int month, int64_t* from, int64_t* to) {
    int64_t first = DaysFromCivil(year, month, 1);
    // Day 0 of the Unix epoch was a Thursday; Monday is weekday 0 here.
    int64_t weekday = ((first + 3) % 7 + 7) % 7;
    int64_t monday = first - weekday;
    *from = monday * kDay;
    *to = (monday + 42) * kDay;
}

}  // namespace calendar_feeds
