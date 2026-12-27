#pragma once

namespace facile::core {

enum class TerrainMaterial {
  Ground, Water, Lava, Dirt, Stone, Sand, Gravel, Granite, Andesite, Diorite, Wood, Leaves, WoodX, WoodZ,
  Vine, RedMushroom, BrownMushroom, NestTop, NestBottom, NestSide, NestFront,
  Planks, CraftingTable, CoalOre, IronOre, Cobblestone
};

// Neutral surface-vertex POD shared by world generation, authoritative
// snapshots and presentation. It carries no ownership, so snapshots can copy
// worker-generated mesh data without exposing world types to the renderer.
struct TerrainVertex {
  float x = 0.0F;
  float y = 0.0F;
  float z = 0.0F;
  float r = 0.0F;
  float g = 0.0F;
  float b = 0.0F;
  TerrainMaterial material = TerrainMaterial::Ground;
  float flow_x = 0, flow_z = 0;
};

} // namespace facile::core
