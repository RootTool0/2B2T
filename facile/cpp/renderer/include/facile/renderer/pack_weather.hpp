#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <cmath>

namespace facile::renderer::pack_weather {
struct Time { std::array<float,4> values{}; };
struct Vertex { std::uint8_t snow=0; std::array<float,2> animation{}; std::array<std::uint32_t,4> bases{}; };
[[nodiscard]] inline std::array<float,2> phase(const Vertex& v, Time time) {
 const auto [ticks,fall_ticks,partial,unused]=time.values; (void)unused;
 if(v.snow==0) { const float t=ticks+v.animation[1]+partial; return {0.0F,std::remainder(-t/32.0F*v.animation[0],32.0F)}; }
 const float t=ticks+partial;
 const float du=t*0.01F*v.animation[2]; const float dv=t*v.animation[3]*0.001F;
 auto base=[&](int i){ return std::bit_cast<double>(std::uint64_t(v.bases[i])|(std::uint64_t(v.bases[i+1])<<32)); };
 return {static_cast<float>(base(0)+double(du)), -(fall_ticks+partial)/512.0F+static_cast<float>(base(2)+double(dv))};
}
} // namespace facile::renderer::pack_weather
