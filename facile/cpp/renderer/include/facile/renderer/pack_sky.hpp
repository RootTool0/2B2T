#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace facile::renderer::pack_sky {
inline constexpr std::uint32_t kSky=0, kSunsetApex=1, kSunsetRim=2, kStar=3, kVoid=4, kFan=5;
struct Vertex { std::array<float,3> pos{}; std::uint32_t kind=0; };
static_assert(sizeof(Vertex)==16);
struct Uniform { std::array<float,16> stars{}; std::array<float,4> color{}, sunrise{}, sun{}; };
static_assert(sizeof(Uniform)==112);
struct Celestial { std::array<float,3> pos{}; std::array<float,2> uv{}; std::uint32_t color=0; };
static_assert(sizeof(Celestial)==24);
inline constexpr std::size_t kCelestialQuads=4;

inline void disc(float y,std::uint32_t kind,std::vector<Vertex>& out) {
 const float sign=y<0?-1.0F:1.0F;
 const Vertex center{{0,y,0},kind};
 for(int i=-180;i<180;i+=45) {
  auto rim=[&](int deg){ const float a=float(deg)*3.14159265358979323846F/180.0F; return Vertex{{sign*512*std::cos(a),y,512*std::sin(a)},kind}; };
  out.insert(out.end(),{center,rim(i),rim(i+45)});
 }
}
inline void horizon(std::vector<Vertex>& out) {
 constexpr std::array<std::array<float,3>,8> c{{{-512,-512,-512},{512,-512,-512},{512,512,-512},{-512,512,-512},{-512,-512,512},{512,-512,512},{512,512,512},{-512,512,512}}};
 constexpr std::array<std::array<int,4>,6> faces{{{0,1,2,3},{4,7,6,5},{0,4,5,1},{3,2,6,7},{0,3,7,4},{1,5,6,2}}};
 for(auto f:faces) for(int i:{f[0],f[1],f[2],f[0],f[2],f[3]}) out.push_back({c[std::size_t(i)],kSky});
}
inline void sunset(std::vector<Vertex>& out) {
 const Vertex apex{{0,0,0},kSunsetApex};
 auto rim=[](int i){float a=float(i)*6.2831853071795864769F/16; return Vertex{{std::sin(a),std::cos(a),0},kSunsetRim};};
 for(int i=0;i<16;++i) out.insert(out.end(),{apex,rim(i),rim(i+1)});
}
inline void end_fan(std::vector<Vertex>& out) {
 const Vertex apex{{0,-16,0},kFan};
 auto rim=[](int i){float a=float(i)*45*3.14159265358979323846F/180; return Vertex{{std::sin(a),16,std::cos(a)},kFan};};
 for(int i=0;i<8;++i) out.insert(out.end(),{apex,rim(i),rim(i+1)});
}
} // namespace facile::renderer::pack_sky
