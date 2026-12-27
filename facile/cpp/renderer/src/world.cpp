#include "facile/renderer/renderer.hpp"
#include "facile/renderer/fluid_pipeline.hpp"
#include "facile/renderer/fog.hpp"

#include <cstring>
#include <numbers>

namespace facile::renderer {
namespace {
constexpr std::uint32_t terrain_vert[] =
#include "terrain.vert.inc"
;
constexpr std::uint32_t terrain_frag[] =
#include "terrain.frag.inc"
;
constexpr std::uint32_t sky_vert[] =
#include "sky.vert.inc"
;
constexpr std::uint32_t sky_frag[] =
#include "sky.frag.inc"
;

struct Shader {
  VkDevice device;
  VkShaderModule module{};
  ~Shader() { if (module) vkDestroyShaderModule(device, module, nullptr); }
  bool load(std::span<const std::uint32_t> code) {
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.pCode = code.data();
    info.codeSize = code.size_bytes();
    return vkCreateShaderModule(device, &info, nullptr, &module) == VK_SUCCESS;
  }
};
} // namespace

bool Renderer::create_world_pipelines() {
  VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(WorldFrame)};
  VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layout.setLayoutCount = 1;
  layout.pSetLayouts = &ui_descriptor_layout_;
  layout.pushConstantRangeCount = 1;
  layout.pPushConstantRanges = &range;
  if (vkCreatePipelineLayout(device_, &layout, nullptr, &world_layout_) != VK_SUCCESS) return false;

  const VkVertexInputBindingDescription binding{0, sizeof(WorldVertex), VK_VERTEX_INPUT_RATE_VERTEX};
  const VkVertexInputAttributeDescription attrs[] = {
      {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
      {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(WorldVertex, u)}};
  VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.lineWidth = 1.0F;
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = viewport.scissorCount = 1;
  VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthCompareOp = VK_COMPARE_OP_GREATER;
  VkPipelineColorBlendAttachmentState attachment{};
  attachment.colorWriteMask = 0xf;
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount = 1;
  blend.pAttachments = &attachment;
  const VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = states;
  VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  pipeline.layout = world_layout_;
  pipeline.renderPass = render_pass_;
  pipeline.pVertexInputState = &input;
  pipeline.pInputAssemblyState = &assembly;
  pipeline.pRasterizationState = &raster;
  pipeline.pViewportState = &viewport;
  pipeline.pMultisampleState = &samples;
  pipeline.pDepthStencilState = &depth;
  pipeline.pColorBlendState = &blend;
  pipeline.pDynamicState = &dynamic;
  const auto make = [&](auto& vs, auto& fs, VkPipeline& result) {
    Shader vertex{device_}, fragment{device_};
    if (!vertex.load(vs) || !fragment.load(fs)) return false;
    const VkPipelineShaderStageCreateInfo stages[] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
         vertex.module, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
         fragment.module, "main", nullptr}};
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    return vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &result) == VK_SUCCESS;
  };
  if (!make(sky_vert, sky_frag, sky_pipeline_)) return false;
  input.vertexBindingDescriptionCount = 1;
  input.pVertexBindingDescriptions = &binding;
  input.vertexAttributeDescriptionCount = 2;
  input.pVertexAttributeDescriptions = attrs;
  depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
  if (!make(terrain_vert, terrain_frag, terrain_pipeline_)) return false;
  const FluidPipelineState fluid;
  attachment = fluid.blend_attachment;
  depth = fluid.depth;
  return make(terrain_vert, terrain_frag, water_pipeline_);
}

void Renderer::destroy_world_pipelines() {
  if (sky_pipeline_) vkDestroyPipeline(device_, sky_pipeline_, nullptr);
  if (terrain_pipeline_) vkDestroyPipeline(device_, terrain_pipeline_, nullptr);
  if (water_pipeline_) vkDestroyPipeline(device_, water_pipeline_, nullptr);
  if (world_layout_) vkDestroyPipelineLayout(device_, world_layout_, nullptr);
  sky_pipeline_ = terrain_pipeline_ = water_pipeline_ = VK_NULL_HANDLE;
  world_layout_ = VK_NULL_HANDLE;
}

bool Renderer::upload_world_atlas(std::uint32_t side, std::span<const std::uint8_t> pixels,
                                  WaterSprites water) {
  if (!initialized_ || side != WaterSprites::side || pixels.size() != side * side * 4ULL * kWorldLayers)
    return false;
  if (!upload_texture(kWorldSlot, pixels.data(), side, side)) return false;
  water_sprites_ = water;
  return true;
}

void Renderer::free_mesh(MeshBuffer& mesh) {
  if (mesh.buffer) vkDestroyBuffer(device_, mesh.buffer, nullptr);
  if (mesh.memory) vkFreeMemory(device_, mesh.memory, nullptr);
  mesh = {};
}

bool Renderer::update_mesh(const ChunkView& chunk, MeshBuffer& mesh) {
  if (mesh.buffer && chunk.mesh_hash && mesh.hash == chunk.mesh_hash &&
      mesh.revision == chunk.revision && mesh.count == chunk.mesh.size()) return true;
  free_mesh(mesh);
  if (chunk.mesh.size() % 6 || chunk.mesh.size() > UINT32_MAX) return false;
  mesh.bounds = ChunkBounds::from(chunk.mesh);
  mesh.count = static_cast<std::uint32_t>(chunk.mesh.size());
  mesh.hash = chunk.mesh_hash;
  mesh.revision = chunk.revision;
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = sizeof(WorldVertex) * chunk.mesh.size();
  info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  if (vkCreateBuffer(device_, &info, nullptr, &mesh.buffer) != VK_SUCCESS) return false;
  VkMemoryRequirements req{};
  vkGetBufferMemoryRequirements(device_, mesh.buffer, &req);
  VkPhysicalDeviceMemoryProperties props{};
  vkGetPhysicalDeviceMemoryProperties(physical_device_, &props);
  constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  alloc.allocationSize = req.size;
  for (; alloc.memoryTypeIndex < props.memoryTypeCount; ++alloc.memoryTypeIndex) {
    const auto i = alloc.memoryTypeIndex;
    if ((req.memoryTypeBits & (1U << i)) && (props.memoryTypes[i].propertyFlags & flags) == flags) break;
  }
  if (alloc.memoryTypeIndex == props.memoryTypeCount ||
      vkAllocateMemory(device_, &alloc, nullptr, &mesh.memory) != VK_SUCCESS ||
      vkBindBufferMemory(device_, mesh.buffer, mesh.memory, 0) != VK_SUCCESS) return false;
  void* mapped = nullptr;
  if (vkMapMemory(device_, mesh.memory, 0, info.size, 0, &mapped) != VK_SUCCESS) return false;
  auto* solid = static_cast<WorldVertex*>(mapped);
  mesh.opaque = static_cast<std::uint32_t>(std::count_if(chunk.mesh.begin(), chunk.mesh.end(),
      [](const auto& v) { return v.material != core::TerrainMaterial::Water; }));
  auto* liquid = solid + mesh.opaque;
  for (std::size_t i = 0; i < chunk.mesh.size(); i += 6) {
    const auto& a = chunk.mesh[i];
    const auto& b = chunk.mesh[i + 1];
    const auto& c = chunk.mesh[i + 2];
    const bool water = a.material == core::TerrainMaterial::Water;
    auto*& dst = water ? liquid : solid;
    const bool crossed = a.material == core::TerrainMaterial::RedMushroom || a.material == core::TerrainMaterial::BrownMushroom;
    const float axis = a.x == c.x ? 1.0F : a.z == c.z || crossed ? 2.0F : 0.0F;
    const bool flow = a.flow_x != 0 || a.flow_z != 0;
    for (const auto& p : chunk.mesh.subspan(i, 6)) {
      float u = axis == 1.0F ? std::abs(p.z - a.z) : std::abs(p.x - a.x);
      float v = axis == 0.0F ? p.z - a.z : b.y - p.y;
      if (water) {
        // The inset under a suspended sheet changes geometry only. Both bottom
        // corners still sample the midpoint of the flowing sprite.
        if (axis != 0) v = p.y == a.y ? 1.F : 1.F + std::floor(a.y) - p.y;
        const auto uv = water_uv(u, v, axis != 0, a.flow_x, a.flow_z);
        u = uv[0];
        v = uv[1];
      }
      *dst++ = {p.x, p.y, p.z, u, v, flow ? 3.F : axis, static_cast<float>(p.material)};
    }
  }
  vkUnmapMemory(device_, mesh.memory);
  return true;
}

bool Renderer::render_world(std::span<const ChunkView> chunks, const Camera& eye, std::uint64_t tick,
                            const UiDrawList& ui, std::span<const WorldVertex> player,
                            std::vector<std::uint8_t>* capture) {
  if (!initialized_ || !ui_textures_[kWorldSlot].view || !upload_ui_vertices(ui)) return false;
  if (player.size_bytes() > kPlayerBytes) return false;
  player_count_ = static_cast<std::uint32_t>(player.size());
  if (!player.empty())
    std::memcpy(static_cast<std::byte*>(ui_vertex_data_) + kUiVertexBufferSize,
                player.data(), player.size_bytes());
  for (auto& item : meshes_) item.second.present = false;
  for (const auto& chunk : chunks) {
    if (chunk.mesh.empty()) continue;
    auto& mesh = meshes_[{chunk.x, chunk.z}];
    if (!update_mesh(chunk, mesh)) {
      free_mesh(mesh);
      return false;
    }
    mesh.present = true;
  }
  for (auto it = meshes_.begin(); it != meshes_.end();) {
    if (!it->second.present) {
      free_mesh(it->second);
      it = meshes_.erase(it);
    } else ++it;
  }
  const auto vp = camera_view_projection(eye, static_cast<float>(width_) / static_cast<float>(height_));
  const float rd = eye.view_distance;
  water_slots_ = water_sprites_.slots(tick, kWaterLayer);
  target_center_ = {0, -1024, 0};
  if (eye.target)
    target_center_ = {eye.target->x + .5F, eye.target->y + .5F, eye.target->z + .5F};
  const float span = std::clamp(rd / 10.0F, 4.0F, 64.0F);
  const auto phase = static_cast<float>((tick / 24000) % 8);
  const float day = static_cast<float>(tick % 24000) / 24000.0F;
  const float angle = (day - 0.25F) * 2.0F * std::numbers::pi_v<float>;
  // Until snapshots carry environment attributes, use a temperate overworld.
  const float light = 0.12F + 0.88F * std::clamp(0.9F + std::cos(angle) * 2.0F, 0.0F, 1.0F);
  WorldFrame frame{vp, {eye.x, eye.y, eye.z, static_cast<float>(tick % 102400)},
                         {0.55F * light, 0.72F * light, light, rd - span},
                         {0.21F * light, 0.41F * light, light, rd},
                         {-std::sin(angle), std::cos(angle), phase, light}};
  if (eye.water_vision_ticks) {
    fog::FogInputs input;
    input.fog_type = fog::FogType::Water;
    input.water_fog_color = fog::rgb(0x050533);
    input.camera_y = eye.y;
    input.render_distance_chunks = static_cast<int>(rd / 16);
    fog::FogState state;
    state.water_vision_time = *eye.water_vision_ticks;
    const auto water = fog::setup_fog({}, state, input);
    const auto linear = [](float c) {
      return c <= .04045F ? c / 12.92F : std::pow((c + .055F) / 1.055F, 2.4F);
    };
    frame.fog = {linear(water.color[0]), linear(water.color[1]), linear(water.color[2]),
                 water.environmental_start};
    // Underwater the sky pass only clears to fog color, freeing its RGB fields.
    frame.sky = {water.environmental_end, water.render_distance_start, 0, rd};
  }
  return render_frame(0, 0, 0, 1, false, &ui, vp, nullptr, capture, &frame);
}

void Renderer::draw_world(VkCommandBuffer cmd, const WorldFrame& frame) {
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, world_layout_, 0, 1,
                          &ui_descriptor_sets_[kWorldSlot], 0, nullptr);
  vkCmdPushConstants(cmd, world_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                     0, sizeof(frame), &frame);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sky_pipeline_);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, terrain_pipeline_);
  // Sky and terrain share Vulkan's minimum 128-byte push constant budget.
  // Only the sky uses the sun direction and moon phase.
  vkCmdPushConstants(cmd, world_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                     offsetof(WorldFrame, sun), sizeof(target_center_), target_center_.data());
  Camera eye;
  eye.x = frame.eye_time[0]; eye.y = frame.eye_time[1]; eye.z = frame.eye_time[2];
  eye.view_distance = frame.sky[3];
  constexpr VkDeviceSize offset = 0;
  std::vector<std::pair<float,const MeshBuffer*>> water;
  for (const auto& item : meshes_) {
    const auto& mesh = item.second;
    if (!mesh.bounds.visible(eye, frame.vp)) continue;
    vkCmdBindVertexBuffers(cmd, 0, 1, &mesh.buffer, &offset);
    vkCmdDraw(cmd, mesh.opaque, 1, 0, 0);
    if (mesh.opaque < mesh.count) {
      const float dx = item.first.first * 16 + 8 - eye.x, dz = item.first.second * 16 + 8 - eye.z;
      water.emplace_back(dx*dx + dz*dz, &mesh);
    }
  }
  if (player_count_) {
    vkCmdBindVertexBuffers(cmd, 0, 1, &ui_vertex_buffer_, &kUiVertexBufferSize);
    vkCmdDraw(cmd, player_count_, 1, 0, 0);
  }
  std::stable_sort(water.begin(), water.end(), [](auto a, auto b) { return a.first > b.first; });
  if (water.empty()) return;
  // The water pass has no selection outline. Reuse sun.xyz for the two frames and atlas layer.
  vkCmdPushConstants(cmd, world_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                     offsetof(WorldFrame, sun), sizeof(water_slots_), water_slots_.data());
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, water_pipeline_);
  for (auto [distance, mesh] : water) {
    vkCmdBindVertexBuffers(cmd, 0, 1, &mesh->buffer, &offset);
    vkCmdDraw(cmd, mesh->count - mesh->opaque, 1, mesh->opaque, 0);
  }
}
} // namespace facile::renderer
