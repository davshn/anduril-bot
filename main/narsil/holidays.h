#ifndef NARSIL_HOLIDAYS_H_
#define NARSIL_HOLIDAYS_H_

#include <vector>

// Colombia's public holidays, without ESP-IDF and without any holiday API. They follow
// Ley 51 de 1983 (Ley Emiliani), in force since 1984: some keep their date, some move to
// the next Monday, and some hang from Easter Sunday.
namespace holidays {

constexpr int kFirstYear = 1984;
constexpr int kLastYear = 9999;

struct Holiday {
    int month = 0;
    int day = 0;
    // The holiday's Spanish name, such as "Batalla de Boyacá".
    const char* name = "";
};

// Easter Sunday of the Gregorian `year`.
void Easter(int year, int* month, int* day);

// The holidays of `year` by date; two can share a day, as on 30 June 2025. Empty
// outside kFirstYear..kLastYear.
std::vector<Holiday> ForYear(int year);

// The names of the holidays on that date: usually none or one.
std::vector<const char*> On(int year, int month, int day);

}  // namespace holidays

#endif  // NARSIL_HOLIDAYS_H_
