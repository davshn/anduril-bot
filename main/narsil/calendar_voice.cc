#include "narsil/calendar_voice.h"

#include <algorithm>
#include <cstdlib>

#include "narsil/holidays.h"

namespace calendar_voice {

namespace {

using calendar_view::Date;

constexpr size_t kMaxSpoken = 10;
constexpr int kYearsAhead = 8;

const char* const kWeekdays[] = {"lunes",   "martes", "miercoles", "jueves",
                                 "viernes", "sabado", "domingo"};
const char* const kMonths[] = {"enero",      "febrero", "marzo",     "abril",
                               "mayo",       "junio",   "julio",     "agosto",
                               "septiembre", "octubre", "noviembre", "diciembre"};

// Lowercase ASCII words: Spanish accents and ñ lose their marks, and anything that is not a
// letter, a digit or a dash separates words.
std::vector<std::string> Words(const std::string& text) {
    std::string plain;
    for (size_t i = 0; i < text.size(); i++) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == 0xC3 && i + 1 < text.size()) {
            unsigned char next = static_cast<unsigned char>(text[++i]) | 0x20;
            switch (next) {
                case 0xA1:
                    plain += 'a';
                    break;
                case 0xA9:
                    plain += 'e';
                    break;
                case 0xAD:
                    plain += 'i';
                    break;
                case 0xB3:
                    plain += 'o';
                    break;
                case 0xBA:
                case 0xBC:
                    plain += 'u';
                    break;
                case 0xB1:
                    plain += 'n';
                    break;
                default:
                    plain += ' ';
            }
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') {
            plain += static_cast<char>(c);
        } else if (c >= 'A' && c <= 'Z') {
            plain += static_cast<char>(c - 'A' + 'a');
        } else {
            plain += ' ';
        }
    }
    std::vector<std::string> words;
    size_t start = 0;
    while (true) {
        start = plain.find_first_not_of(' ', start);
        if (start == std::string::npos) {
            return words;
        }
        size_t end = plain.find(' ', start);
        words.push_back(plain.substr(start, end == std::string::npos ? end : end - start));
        if (end == std::string::npos) {
            return words;
        }
        start = end;
    }
}

int IndexOf(const char* const* names, int count, const std::string& word) {
    for (int i = 0; i < count; i++) {
        if (word == names[i]) {
            return i;
        }
    }
    return -1;
}

bool Number(const std::string& word, int max_digits, int* value) {
    if (word.empty() || static_cast<int>(word.size()) > max_digits) {
        return false;
    }
    for (char c : word) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    *value = std::atoi(word.c_str());
    return true;
}

bool Valid(const Date& date) {
    if (date.month < 1 || date.month > 12 || date.day < 1 || date.day > 31) {
        return false;
    }
    return calendar_view::AddDays(date, 0) == date;
}

bool Before(const Date& a, const Date& b) {
    return calendar_view::StartOf(a) < calendar_view::StartOf(b);
}

bool IsoDate(const std::string& word, Date* date) {
    if (word.size() != 10 || word[4] != '-' || word[7] != '-') {
        return false;
    }
    Date parsed;
    if (!Number(word.substr(0, 4), 4, &parsed.year) ||
        !Number(word.substr(5, 2), 2, &parsed.month) ||
        !Number(word.substr(8, 2), 2, &parsed.day) || !Valid(parsed)) {
        return false;
    }
    *date = parsed;
    return true;
}

// The next `day` of a month, today included.
bool NextDayOfMonth(int day, const Date& today, Date* date) {
    for (int k = 0; k <= 12; k++) {
        int index = today.year * 12 + today.month - 1 + k;
        Date candidate{index / 12, index % 12 + 1, day};
        if (Valid(candidate) && !Before(candidate, today)) {
            *date = candidate;
            return true;
        }
    }
    return false;
}

// The next `day` of `month`, today included.
bool NextDate(int day, int month, const Date& today, Date* date) {
    for (int year = today.year; year <= today.year + kYearsAhead; year++) {
        Date candidate{year, month, day};
        if (Valid(candidate) && !Before(candidate, today)) {
            *date = candidate;
            return true;
        }
    }
    return false;
}

// "8", "8 de diciembre" or "8 de diciembre de 2027".
bool DayWords(const std::vector<std::string>& words, const Date& today, Date* date) {
    int day = 0;
    if (words.empty() || !Number(words[0], 2, &day) || day < 1 || day > 31) {
        return false;
    }
    if (words.size() == 1) {
        return NextDayOfMonth(day, today, date);
    }
    if (words.size() < 3 || words[1] != "de") {
        return false;
    }
    int month = IndexOf(kMonths, 12, words[2]) + 1;
    if (month == 0) {
        return false;
    }
    if (words.size() == 3) {
        return NextDate(day, month, today, date);
    }
    int year = 0;
    Date explicit_date{0, month, day};
    if (words.size() != 5 || (words[3] != "de" && words[3] != "del") ||
        !Number(words[4], 4, &year) || year < 1970) {
        return false;
    }
    explicit_date.year = year;
    if (!Valid(explicit_date)) {
        return false;
    }
    *date = explicit_date;
    return true;
}

}  // namespace

bool ParseDay(const std::string& text, const Date& today, Date* date) {
    std::vector<std::string> words;
    bool next = false;
    for (auto& word : Words(text)) {
        // "en la tarde", "por la mañana", "a las 3": the time of day does not change the day.
        if (word == "en" || word == "por" || word == "a") {
            break;
        }
        if (word == "proximo" || word == "proxima" || word == "viene") {
            next = true;
        } else if (word != "el" && word != "la" && word != "este" && word != "esta" &&
                   word != "que" && word != "dia") {
            words.push_back(word);
        }
    }

    if (words.empty() || (words.size() == 1 && words[0] == "hoy")) {
        *date = today;
        return !next;
    }
    if (words.size() == 1 && !next) {
        if (words[0] == "manana") {
            *date = calendar_view::AddDays(today, 1);
            return true;
        }
        if (words[0] == "ayer") {
            *date = calendar_view::AddDays(today, -1);
            return true;
        }
        if (words[0] == "anteayer" || words[0] == "antier") {
            *date = calendar_view::AddDays(today, -2);
            return true;
        }
        if (IsoDate(words[0], date)) {
            return true;
        }
    }
    if (words.size() == 2 && words[0] == "pasado" && words[1] == "manana" && !next) {
        *date = calendar_view::AddDays(today, 2);
        return true;
    }

    int weekday = IndexOf(kWeekdays, 7, words[0]);
    if (weekday >= 0 && words.size() == 1) {
        int ahead = (weekday - calendar_view::Weekday(today) + 7) % 7;
        if (ahead == 0 && next) {
            ahead = 7;
        }
        *date = calendar_view::AddDays(today, ahead);
        return true;
    }
    if (weekday >= 0) {
        words.erase(words.begin());
    }
    Date parsed;
    if (next || !DayWords(words, today, &parsed)) {
        return false;
    }
    // "el martes 14" when the 14th is not a Tuesday: ask again rather than guess which one.
    if (weekday >= 0 && calendar_view::Weekday(parsed) != weekday) {
        return false;
    }
    *date = parsed;
    return true;
}

std::string DayAnswer(const Date& date, const std::vector<calendar_view::Item>& items,
                      const std::vector<std::string>& names, bool events_known) {
    std::string answer = calendar_view::DayTitle(date) + " de " + std::to_string(date.year) + ".";
    std::vector<const char*> holidays = holidays::On(date.year, date.month, date.day);
    if (holidays.empty()) {
        answer += " No es festivo.";
    } else {
        answer += " Es festivo: ";
        for (size_t i = 0; i < holidays.size(); i++) {
            answer += (i == 0 ? "" : ", ") + std::string(holidays[i]);
        }
        answer += ".";
    }
    bool any_calendar = std::any_of(names.begin(), names.end(),
                                    [](const std::string& name) { return !name.empty(); });
    if (!any_calendar) {
        return answer + " No hay calendarios conectados a la barriga.";
    }
    if (!events_known) {
        return answer + " No tengo descargados tus eventos de ese día.";
    }

    std::vector<calendar_view::Item> day = calendar_view::OnDay(date, items);
    if (day.empty()) {
        return answer + " No tienes eventos.";
    }
    answer +=
        " Tienes " + std::to_string(day.size()) + (day.size() == 1 ? " evento: " : " eventos: ");
    for (size_t i = 0; i < day.size() && i < kMaxSpoken; i++) {
        const calendar_view::Item& item = day[i];
        std::string time = calendar_view::TimeOnDay(item, date);
        if (time.compare(0, 4, "Todo") == 0) {
            time[0] = 't';
        }
        answer += (i == 0 ? "" : "; ") + time + ", ";
        answer += item.event.summary.empty() ? "(sin título)" : item.event.summary;
        if (item.calendar >= 0 && item.calendar < static_cast<int>(names.size()) &&
            !names[item.calendar].empty()) {
            answer += " (" + names[item.calendar] + ")";
        }
    }
    if (day.size() > kMaxSpoken) {
        answer += "; y " + std::to_string(day.size() - kMaxSpoken) + " más";
    }
    return answer + ".";
}

}  // namespace calendar_voice
