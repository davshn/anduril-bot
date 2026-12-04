#include "narsil/alarm_schedule.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace alarms {

namespace {

constexpr int64_t kDay = 24 * 60 * 60;
// 2025-01-01 00:00: before it, the OTA answer has not set the clock yet.
constexpr int64_t kKnownFrom = 1735689600;

const char* const kWeekdays[] = {"domingo", "lunes",   "martes", "miércoles",
                                 "jueves",  "viernes", "sábado"};
const char* const kMonths[] = {"enero",      "febrero", "marzo",     "abril",
                               "mayo",       "junio",   "julio",     "agosto",
                               "septiembre", "octubre", "noviembre", "diciembre"};

struct DayName {
    const char* name;
    int weekday;
};

const DayName kDayNames[] = {
    {"domingo", 0},   {"sunday", 0},  {"lunes", 1},     {"monday", 1},
    {"martes", 2},    {"tuesday", 2}, {"miércoles", 3}, {"miercoles", 3},
    {"wednesday", 3}, {"jueves", 4},  {"thursday", 4},  {"viernes", 5},
    {"friday", 5},    {"sábado", 6},  {"sabado", 6},    {"saturday", 6},
};

enum class DayKind { kAny, kToday, kTomorrow, kWeekday };

int64_t DayOf(int64_t seconds) {
    return seconds >= 0 ? seconds / kDay : (seconds - kDay + 1) / kDay;
}

// 0 is Sunday; day 0 (1970-01-01) was a Thursday.
int Weekday(int64_t day) { return static_cast<int>(((day % 7) + 7 + 4) % 7); }

// Howard Hinnant's civil_from_days.
void Civil(int64_t day, int* year, int* month, int* month_day) {
    int64_t z = day + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp < 10 ? mp + 3 : mp - 9;
    *year = static_cast<int>(yoe + era * 400 + (m <= 2 ? 1 : 0));
    *month = static_cast<int>(m);
    *month_day = static_cast<int>(d);
}

bool Allowed(Repeat repeat, int weekday) {
    switch (repeat) {
        case Repeat::kWeekdays:
            return weekday >= 1 && weekday <= 5;
        case Repeat::kWeekends:
            return weekday == 0 || weekday == 6;
        default:
            return true;
    }
}

std::string Trim(const std::string& text) {
    size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return "";
    }
    size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

std::string Lower(const std::string& text) {
    std::string lower = Trim(text);
    for (auto& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return lower;
}

// True when the request has no word that says what to do, such as "Alarma" or "una alarma en
// 5 minutos": only words about the alarm and its time, or numbers.
bool SaysNothing(const std::string& request) {
    static const char* const kFiller[] = {"alarma", "alarmas", "una",     "un",   "pon",  "ponme",
                                          "poner",  "la",      "el",      "en",   "a",    "las",
                                          "de",     "minuto",  "minutos", "hora", "horas"};
    std::string lower = Lower(request);
    std::string word;
    for (size_t i = 0; i <= lower.size(); i++) {
        unsigned char c = i < lower.size() ? static_cast<unsigned char>(lower[i]) : ' ';
        // "¡" and "¿" are punctuation even though they are not ASCII.
        if (c == 0xC2 && i + 1 < lower.size() &&
            (static_cast<unsigned char>(lower[i + 1]) == 0xA1 ||
             static_cast<unsigned char>(lower[i + 1]) == 0xBF)) {
            i++;
            c = ' ';
        }
        if (std::isalnum(c) || c >= 0x80) {
            word += static_cast<char>(c);
            continue;
        }
        if (word.empty()) {
            continue;
        }
        bool number = std::all_of(word.begin(), word.end(),
                                  [](unsigned char d) { return std::isdigit(d) != 0; });
        if (!number &&
            std::find(std::begin(kFiller), std::end(kFiller), word) == std::end(kFiller)) {
            return false;
        }
        word.clear();
    }
    return true;
}

std::string Format(const char* format, int a, int b) {
    char buffer[64];
    snprintf(buffer, sizeof(buffer), format, a, b);
    return buffer;
}

std::string Clock(int64_t seconds) {
    int64_t of_day = seconds - DayOf(seconds) * kDay;
    return Format("%02d:%02d", static_cast<int>(of_day / 3600), static_cast<int>(of_day / 60 % 60));
}

std::string DayWord(int64_t moment, int64_t now) {
    int64_t day = DayOf(moment);
    int64_t diff = day - DayOf(now);
    if (diff == 0) {
        return "hoy";
    }
    if (diff == 1) {
        return "mañana";
    }
    std::string word = std::string("el ") + kWeekdays[Weekday(day)];
    if (diff < 0 || diff > 6) {
        int year, month, month_day;
        Civil(day, &year, &month, &month_day);
        word += " " + std::to_string(month_day) + " de " + kMonths[month - 1];
    }
    return word;
}

std::string Until(int64_t moment, int64_t now) {
    int64_t seconds = moment - now;
    if (seconds < 60) {
        return "en menos de un minuto";
    }
    int64_t minutes = (seconds + 59) / 60;
    int64_t days = minutes / (24 * 60);
    int64_t hours = minutes % (24 * 60) / 60;
    minutes %= 60;
    std::string text = "en ";
    if (days > 0) {
        text += std::to_string(days) + (days == 1 ? " día" : " días");
        if (hours > 0) {
            text += " " + std::to_string(hours) + " h";
        }
        return text;
    }
    if (hours > 0) {
        text += std::to_string(hours) + " h";
        if (minutes > 0) {
            text += " " + std::to_string(minutes) + " min";
        }
        return text;
    }
    return text + std::to_string(minutes) + " min";
}

std::string Describe(const Alarm& alarm, int64_t now) {
    std::string at = " a las " + Clock(alarm.next);
    std::string text = "Alarma " + std::to_string(alarm.id) + ": ";
    const char* every = alarm.repeat == Repeat::kDaily      ? "todos los días"
                        : alarm.repeat == Repeat::kWeekdays ? "de lunes a viernes"
                        : alarm.repeat == Repeat::kWeekends ? "los fines de semana"
                                                            : nullptr;
    if (every == nullptr) {
        text += DayWord(alarm.next, now) + at + " (" + Until(alarm.next, now) + ")";
    } else {
        text += std::string(every) + at + ", la próxima " + DayWord(alarm.next, now) + " (" +
                Until(alarm.next, now) + ")";
    }
    return text + ", \"" + alarm.request + "\".";
}

bool ParseDay(const std::string& name, DayKind* kind, int* weekday) {
    std::string day = Lower(name);
    if (day.empty()) {
        *kind = DayKind::kAny;
        return true;
    }
    if (day == "hoy" || day == "today") {
        *kind = DayKind::kToday;
        return true;
    }
    if (day == "mañana" || day == "manana" || day == "tomorrow") {
        *kind = DayKind::kTomorrow;
        return true;
    }
    for (const auto& entry : kDayNames) {
        if (day == entry.name) {
            *kind = DayKind::kWeekday;
            *weekday = entry.weekday;
            return true;
        }
    }
    return false;
}

int64_t AfterOn(const Alarm& alarm, int64_t after) {
    for (int64_t day = DayOf(after); day <= DayOf(after) + 8; day++) {
        if (!Allowed(alarm.repeat, Weekday(day))) {
            continue;
        }
        int64_t moment = day * kDay + alarm.hour * 3600 + alarm.minute * 60;
        if (moment > after) {
            return moment;
        }
    }
    return 0;
}

int FreeId(const std::vector<Alarm>& list) {
    for (int id = 1;; id++) {
        bool used = std::any_of(list.begin(), list.end(),
                                [id](const Alarm& alarm) { return alarm.id == id; });
        if (!used) {
            return id;
        }
    }
}

bool ParseNumber(const std::string& text, int64_t min, int64_t max, int64_t* value) {
    if (text.empty() || text.size() > 20) {
        return false;
    }
    char* end = nullptr;
    long long parsed = strtoll(text.c_str(), &end, 10);
    if (end != text.c_str() + text.size() || parsed < min || parsed > max) {
        return false;
    }
    *value = parsed;
    return true;
}

}  // namespace

bool ClockKnown(int64_t now) { return now >= kKnownFrom; }

bool ParseRepeat(const std::string& name, Repeat* repeat) {
    std::string value = Lower(name);
    if (value.empty() || value == "once") {
        *repeat = Repeat::kOnce;
    } else if (value == "daily") {
        *repeat = Repeat::kDaily;
    } else if (value == "weekdays") {
        *repeat = Repeat::kWeekdays;
    } else if (value == "weekends") {
        *repeat = Repeat::kWeekends;
    } else {
        return false;
    }
    return true;
}

const char* RepeatName(Repeat repeat) {
    switch (repeat) {
        case Repeat::kDaily:
            return "daily";
        case Repeat::kWeekdays:
            return "weekdays";
        case Repeat::kWeekends:
            return "weekends";
        default:
            return "once";
    }
}

AddResult Add(std::vector<Alarm>& list, const SetRequest& request, int64_t now) {
    if (!ClockKnown(now)) {
        return {"Todavía no sé la hora; inténtalo en un momento.", ""};
    }
    if (list.size() >= kMaxAlarms) {
        return {"Ya hay " + std::to_string(kMaxAlarms) + " alarmas; cancela una primero.", ""};
    }
    Alarm alarm;
    alarm.tv = request.tv;
    alarm.request = Trim(request.request);
    std::replace_if(
        alarm.request.begin(), alarm.request.end(),
        [](char c) { return c == '\n' || c == '\r' || c == '\t'; }, ' ');
    if (SaysNothing(alarm.request)) {
        return {"Falta qué hacer cuando suene.", ""};
    }
    if (alarm.request.size() > kMaxRequest) {
        return {"La acción es muy larga; dímela más corta.", ""};
    }
    if (!ParseRepeat(request.repeat, &alarm.repeat)) {
        return {"Repetición desconocida: " + Trim(request.repeat) + ".", ""};
    }
    DayKind kind = DayKind::kAny;
    int weekday = 0;
    if (!ParseDay(request.day, &kind, &weekday)) {
        return {"Día desconocido: " + Trim(request.day) + ".", ""};
    }
    if (request.hour < 0 && request.in_minutes == 0) {
        return {"Dime a qué hora o en cuántos minutos.", ""};
    }
    if (request.hour >= 0 && request.in_minutes != 0) {
        return {"Dime una hora o unos minutos, no ambos.", ""};
    }

    if (request.in_minutes != 0) {
        if (request.in_minutes < 1 || request.in_minutes > 24 * 60) {
            return {"Los minutos deben ir de 1 a 1440.", ""};
        }
        if (alarm.repeat != Repeat::kOnce) {
            return {"Para repetirla dime la hora.", ""};
        }
        alarm.next = now + static_cast<int64_t>(request.in_minutes) * 60;
    } else {
        if (request.hour > 23) {
            return {"La hora debe ir de 0 a 23.", ""};
        }
        if (request.minute < 0 || request.minute > 59) {
            return {"Los minutos deben ir de 0 a 59.", ""};
        }
        std::string period = Lower(request.period);
        std::vector<int> hours;
        if (period == "am") {
            if (request.hour > 12) {
                return {"Las " + std::to_string(request.hour) + " no pueden ser de la mañana.", ""};
            }
            hours = {request.hour % 12};
        } else if (period == "pm") {
            if (request.hour == 0) {
                return {"Las 0 no pueden ser de la tarde.", ""};
            }
            hours = {request.hour < 12 ? request.hour + 12 : request.hour};
        } else if (period.empty()) {
            if (request.hour >= 1 && request.hour <= 12) {
                hours = {request.hour % 12, request.hour % 12 + 12};
            } else {
                hours = {request.hour};
            }
        } else {
            return {"Periodo desconocido: " + Trim(request.period) + ".", ""};
        }

        int64_t today = DayOf(now);
        for (int64_t day = today; day <= today + 8 && alarm.next == 0; day++) {
            if (kind == DayKind::kToday && day != today) {
                break;
            }
            if (kind == DayKind::kTomorrow && day == today) {
                continue;
            }
            if (kind == DayKind::kTomorrow && alarm.repeat == Repeat::kOnce && day > today + 1) {
                break;
            }
            if (kind == DayKind::kWeekday && (day == today || Weekday(day) != weekday)) {
                continue;
            }
            if (!Allowed(alarm.repeat, Weekday(day))) {
                continue;
            }
            for (int hour : hours) {
                int64_t moment = day * kDay + hour * 3600 + request.minute * 60;
                if (moment > now) {
                    alarm.next = moment;
                    break;
                }
            }
        }
        if (alarm.next == 0) {
            return {kind == DayKind::kToday ? "Esa hora ya pasó hoy."
                                            : "Ese día no está en la repetición.",
                    ""};
        }
    }

    int64_t of_day = alarm.next - DayOf(alarm.next) * kDay;
    alarm.hour = static_cast<int>(of_day / 3600);
    alarm.minute = static_cast<int>(of_day / 60 % 60);
    alarm.id = FreeId(list);
    list.push_back(alarm);
    return {"", Describe(alarm, now) + " Son las " + Clock(now) + "."};
}

std::string Cancel(std::vector<Alarm>& list, int id) {
    if (id == 0) {
        size_t count = list.size();
        list.clear();
        return count == 0 ? "No hay alarmas."
                          : "Alarmas canceladas: " + std::to_string(count) + ".";
    }
    auto found =
        std::find_if(list.begin(), list.end(), [id](const Alarm& alarm) { return alarm.id == id; });
    if (found == list.end()) {
        return "No hay alarma " + std::to_string(id) + ".";
    }
    list.erase(found);
    return "Alarma " + std::to_string(id) + " cancelada.";
}

Due CheckDue(const Alarm& alarm, int64_t now) {
    if (now < alarm.next) {
        return {DueAction::kWait, alarm.next};
    }
    int64_t next = alarm.repeat == Repeat::kOnce ? 0 : AfterOn(alarm, now);
    bool on_time = now - alarm.next <= kLateGraceSeconds;
    return {on_time ? DueAction::kFire : DueAction::kSkip, next};
}

std::string FireText(const Alarm& alarm) { return "Alarma: " + alarm.request; }

std::string ListText(const std::vector<Alarm>& list, int64_t now) {
    int year, month, month_day;
    Civil(DayOf(now), &year, &month, &month_day);
    std::string text = "Son las " + Clock(now) + " del " + kWeekdays[Weekday(DayOf(now))] + " " +
                       std::to_string(month_day) + " de " + kMonths[month - 1] + ".";
    if (list.empty()) {
        return text + " No hay alarmas.";
    }
    std::vector<const Alarm*> sorted;
    for (const auto& alarm : list) {
        sorted.push_back(&alarm);
    }
    std::sort(sorted.begin(), sorted.end(), [](const Alarm* a, const Alarm* b) {
        return a->next != b->next ? a->next < b->next : a->id < b->id;
    });
    for (const auto* alarm : sorted) {
        text += " " + Describe(*alarm, now);
    }
    return text;
}

const Alarm* Next(const std::vector<Alarm>& list) {
    const Alarm* next = nullptr;
    for (const auto& alarm : list) {
        if (next == nullptr || alarm.next < next->next ||
            (alarm.next == next->next && alarm.id < next->id)) {
            next = &alarm;
        }
    }
    return next;
}

std::string ShortLabel(const Alarm& alarm, int64_t now) {
    int64_t day = DayOf(alarm.next);
    int64_t diff = day - DayOf(now);
    std::string word;
    if (diff == 0) {
        word = "Hoy";
    } else if (diff == 1) {
        word = "Mañana";
    } else {
        word = kWeekdays[Weekday(day)];
        word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
        if (diff < 0 || diff > 6) {
            int year, month, month_day;
            Civil(day, &year, &month, &month_day);
            word += Format(" %d/%d", month_day, month);
        }
    }
    return word + " " + Clock(alarm.next) + " · " + alarm.request;
}

std::string Serialize(const std::vector<Alarm>& list) {
    std::string text;
    for (const auto& alarm : list) {
        text += std::to_string(alarm.id) + "|" + std::to_string(alarm.hour) + "|" +
                std::to_string(alarm.minute) + "|" + RepeatName(alarm.repeat) + "|" +
                std::to_string(alarm.next) + "|" + (alarm.tv ? "1" : "0") + "|" + alarm.request +
                "\n";
    }
    return text;
}

std::vector<Alarm> Parse(const std::string& text) {
    std::vector<Alarm> list;
    size_t start = 0;
    while (start < text.size() && list.size() < kMaxAlarms) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        std::string line = text.substr(start, end - start);
        start = end + 1;

        std::vector<std::string> fields;
        size_t at = 0;
        for (int i = 0; i < 6; i++) {
            size_t bar = line.find('|', at);
            if (bar == std::string::npos) {
                break;
            }
            fields.push_back(line.substr(at, bar - at));
            at = bar + 1;
        }
        if (fields.size() != 6) {
            continue;
        }
        Alarm alarm;
        int64_t id, hour, minute, next, tv;
        alarm.request = line.substr(at);
        if (!ParseNumber(fields[0], 1, 99, &id) || !ParseNumber(fields[1], 0, 23, &hour) ||
            !ParseNumber(fields[2], 0, 59, &minute) || !ParseRepeat(fields[3], &alarm.repeat) ||
            fields[3].empty() || !ParseNumber(fields[4], 1, INT64_MAX, &next) ||
            !ParseNumber(fields[5], 0, 1, &tv) || alarm.request.empty()) {
            continue;
        }
        alarm.id = static_cast<int>(id);
        alarm.hour = static_cast<int>(hour);
        alarm.minute = static_cast<int>(minute);
        alarm.next = next;
        alarm.tv = tv == 1;
        list.push_back(alarm);
    }
    return list;
}

}  // namespace alarms
