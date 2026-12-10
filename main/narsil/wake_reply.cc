#include "narsil/wake_reply.h"

#include <esp_random.h>

#include <array>

extern const char wake_si_ogg_start[] asm("_binary_wake_si_ogg_start");
extern const char wake_si_ogg_end[] asm("_binary_wake_si_ogg_end");
extern const char wake_dime_ogg_start[] asm("_binary_wake_dime_ogg_start");
extern const char wake_dime_ogg_end[] asm("_binary_wake_dime_ogg_end");
extern const char wake_aqui_ogg_start[] asm("_binary_wake_aqui_ogg_start");
extern const char wake_aqui_ogg_end[] asm("_binary_wake_aqui_ogg_end");

std::string_view WakeReplySound() {
    static const std::array<std::string_view, 3> kReplies = {
        std::string_view(wake_si_ogg_start, wake_si_ogg_end - wake_si_ogg_start),
        std::string_view(wake_dime_ogg_start, wake_dime_ogg_end - wake_dime_ogg_start),
        std::string_view(wake_aqui_ogg_start, wake_aqui_ogg_end - wake_aqui_ogg_start),
    };
    return kReplies[esp_random() % kReplies.size()];
}
