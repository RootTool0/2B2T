#include "facile/world/generation.hpp"
#include "facile/world/water.hpp"

#include <cstdint>

namespace facile::world {

void cap_surface(Chunk& chunk) {
  const auto* surface = chunk.generation_heightmap(HeightmapType::WorldSurfaceWg);
  for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
    const int top = surface->highest_taken(x, z);
    for (int i = 0; i < 4; ++i) {
      const core::BlockPos p{x, top - i, z};
      if (chunk.get_block(p) != kStoneState) break;
      chunk.set_block(p, i ? kDirtState : kGrassState);
    }
  }
}

ChunkMesh OverworldGenerator::build_surface_mesh(core::ChunkPos pos, bool grass_cap) const {
  ChunkMap chunks;
  for (int z = -1; z <= 1; ++z) for (int x = -1; x <= 1; ++x) {
    const core::ChunkPos key{pos.x + x, pos.z + z};
    auto chunk = std::make_shared<Chunk>(generate_chunk(key));
    if (grass_cap) cap_surface(*chunk);
    chunks.put(key, std::move(chunk));
  }
  for (int z = -1; z <= 1; ++z) for (int x = -1; x <= 1; ++x)
    decorate_trees(chunks, {pos.x + x, pos.z + z});
  return mesh_chunk(chunks, *chunks.get(pos));
}

ChunkMesh mesh_chunk(const ChunkMap& chunks, const Chunk& chunk) {
  ChunkMesh mesh;
  mesh.vertices.reserve(256 * 6);
  const auto* surface = chunk.generation_heightmap(HeightmapType::WorldSurfaceWg);
  const auto pos = chunk.pos();
  const auto west = chunks.get({pos.x-1,pos.z}), east = chunks.get({pos.x+1,pos.z});
  const auto north = chunks.get({pos.x,pos.z-1}), south = chunks.get({pos.x,pos.z+1});
  for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
    const int top = surface ? surface->highest_taken(x,z) : chunk.highest_section_y() + 15;
    for (int y = top; y >= chunk.min_y(); --y) {
      const core::BlockPos p{pos.x * 16 + x, y, pos.z * 16 + z};
      const auto state = chunk.get_block(p);
      if (state == kAirState) continue;
      const float a = static_cast<float>(p.x), b = static_cast<float>(y), c = static_cast<float>(p.z);
      const float A = a+1, C = c+1;
      const auto face = OverworldGenerator::append_quad;
      if (is_vine(state)) {
        constexpr float inset = 1.F / 16;
        if (state == kVineEastState || state == kVineWestState) {
          const float plane = state == kVineEastState ? A - inset : a + inset;
          face(mesh,{plane,b,c},{plane,b+1,c},{plane,b+1,C},{plane,b,C},state);
        } else {
          const float plane = state == kVineSouthState ? C - inset : c + inset;
          face(mesh,{a,b,plane},{a,b+1,plane},{A,b+1,plane},{A,b,plane},state);
        }
        continue;
      }
      if (is_mushroom(state)) {
        face(mesh,{a,b,c},{a,b+1,c},{A,b+1,C},{A,b,C},state);
        face(mesh,{a,b,C},{a,b+1,C},{A,b+1,c},{A,b,c},state);
        continue;
      }
      const bool water = is_water(state);
      const auto exposed = [&](const Chunk* other, core::BlockPos q) {
        if (!other || q.y < chunk.min_y()) return false;
        const auto neighbor = other->get_block(q);
        return neighbor == kAirState || neighbor == kOakLeavesState || is_vine(neighbor) ||
               is_mushroom(neighbor) || (!water && is_water(neighbor));
      };
      const bool up = exposed(&chunk,p.offset(0,1,0)), down = exposed(&chunk,p.offset(0,-1,0));
      const bool w = exposed(x == 0 ? west.get() : &chunk,p.offset(-1,0,0));
      const bool e = exposed(x == 15 ? east.get() : &chunk,p.offset(1,0,0));
      const bool n = exposed(z == 0 ? north.get() : &chunk,p.offset(0,0,-1));
      const bool s = exposed(z == 15 ? south.get() : &chunk,p.offset(0,0,1));
      if (!(up || down || w || e || n || s)) continue;
      const float base = b + (water && down ? .001F : 0.F);
      const float inset = water ? .001F : 0.F;
      const auto corner = [&](int dx, int dz) {
        return water ? b + water_corner(chunks,p,dx,dz) - (up ? .001F : 0.F) : b+1;
      };
      const float nw = corner(-1,-1), ne = corner(1,-1), se = corner(1,1), sw = corner(-1,1);
      if (up) {
        face(mesh,{a,nw,c},{A,ne,c},{A,se,C},{a,sw,C},state);
        if (water) {
          const auto flow = water_current(chunks,p).horizontal().normalize();
          for (auto it = mesh.vertices.end()-6; it != mesh.vertices.end(); ++it) {
            it->flow_x = static_cast<float>(flow.x);
            it->flow_z = static_cast<float>(flow.z);
          }
        }
      }
      if (down) face(mesh,{a,base,c},{a,base,C},{A,base,C},{A,base,c},state == kGrassState ? kDirtState : state);
      if (w) face(mesh,{a+inset,base,c},{a+inset,nw,c},{a+inset,sw,C},{a+inset,base,C},state);
      if (e) face(mesh,{A-inset,base,C},{A-inset,se,C},{A-inset,ne,c},{A-inset,base,c},state);
      if (n) face(mesh,{A,base,c+inset},{A,ne,c+inset},{a,nw,c+inset},{a,base,c+inset},state);
      if (s) face(mesh,{a,base,C-inset},{a,sw,C-inset},{A,se,C-inset},{A,base,C-inset},state);
    }
  }
  return mesh;
}
} // namespace facile::world
