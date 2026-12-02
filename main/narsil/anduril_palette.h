#ifndef NARSIL_ANDURIL_PALETTE_H_
#define NARSIL_ANDURIL_PALETTE_H_

#include <cstdint>

// The forest palette of the owner's anduril-proxy app (src/renderer/src/styles.css).
// Its semi-transparent tints are precomputed over the surface they sit on.
namespace anduril_palette {

namespace light {
constexpr uint32_t kSurface0 = 0xE2E8CF;  // page
constexpr uint32_t kSurface1 = 0xEBF0DE;  // bars
constexpr uint32_t kSurface2 = 0xF5F8EC;  // cards
constexpr uint32_t kText0 = 0x1F2A17;
constexpr uint32_t kText1 = 0x36452A;
constexpr uint32_t kText2 = 0x4B5B3C;
constexpr uint32_t kLine = 0xBFC6AE;  // text-0 at 18% over surface-0
constexpr uint32_t kAccent = 0x4E7D2A;
constexpr uint32_t kSelected = 0xCCD9BA;  // accent at 20% over surface-1
constexpr uint32_t kDanger = 0xB3302A;
}  // namespace light

namespace dark {
constexpr uint32_t kSurface0 = 0x141A12;
constexpr uint32_t kSurface1 = 0x19211A;
constexpr uint32_t kSurface2 = 0x1F2A1F;
constexpr uint32_t kSurface3 = 0x253223;  // buttons, inputs
constexpr uint32_t kText0 = 0xE6ECD9;
constexpr uint32_t kText1 = 0xC3CCB2;
constexpr uint32_t kText2 = 0x9EAA8C;
constexpr uint32_t kLine = 0x353D2F;  // text-2 at 24% over surface-0
constexpr uint32_t kAccent = 0x9CCC65;
constexpr uint32_t kOnAccent = 0x141A12;
constexpr uint32_t kSelected = 0x2C3D25;  // accent at 20% over surface-1
constexpr uint32_t kSuccess = 0x4FD1B8;
constexpr uint32_t kDanger = 0xFF7A66;
constexpr uint32_t kWarning = 0xFFC94D;
}  // namespace dark

}  // namespace anduril_palette

#endif  // NARSIL_ANDURIL_PALETTE_H_
