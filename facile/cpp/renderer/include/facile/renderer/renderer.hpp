#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "facile/renderer/draw_list.hpp"
#include "facile/renderer/cull.hpp"
#include "facile/renderer/block_light.hpp"
#include "facile/renderer/arena.hpp"
#include "facile/renderer/census.hpp"
#include "facile/renderer/fluid_pipeline.hpp"
#include "facile/renderer/water_sprite.hpp"
#include "facile/renderer/page_runs.hpp"
#include "facile/renderer/flat.hpp"
#include "facile/renderer/section_fade.hpp"
#include "facile/renderer/resident.hpp"
#include "facile/renderer/hold.hpp"
#include "facile/renderer/reuse.hpp"
#include "facile/renderer/compositor.hpp"
#include "facile/renderer/core_lines.hpp"
#include "facile/renderer/core_sky.hpp"
#include "facile/renderer/lightning.hpp"
#include "facile/renderer/custom_sky.hpp"
#include "facile/renderer/sunrise_fan.hpp"
#include "facile/renderer/world_primitives.hpp"
#include "facile/renderer/core_text.hpp"
#include "facile/renderer/pack_lines.hpp"
#include "facile/renderer/pack_sky.hpp"
#include "facile/renderer/pack_weather.hpp"
#include "facile/renderer/animate.hpp"
#include "facile/renderer/gpu_culling.hpp"
#include "facile/renderer/pack_images.hpp"

#include <vulkan/vulkan.h>

struct SDL_Window;

namespace facile::renderer {

struct WorldVertex { float x, y, z, u, v, axis, material; };

struct UiVertex {
  float position[2]; // normalized device coordinates
  float uv[2];       // texture space, v = 0 at the top row
  float color[4];
  float clip_w = 1;  // perspective interpolation for first-person models
};

struct UiBatch {
  std::uint32_t texture_id = 0;
  std::uint32_t first_vertex = 0;
  std::uint32_t vertex_count = 0;
};

struct UiDrawList {
  std::vector<UiVertex> vertices;
  std::vector<UiBatch> batches;
  // A negative radius leaves gameplay and the main title on the direct path.
  int menu_radius = -1;
  int gui_width = 0, gui_height = 0, list_top = 0, list_bottom = 0;
  int list_width = 0, list_gap = 0;
  bool inventory = false;
  std::size_t background_vertices = 0;

  void quad(std::uint32_t texture, UiVertex tl, UiVertex bl, UiVertex tr, UiVertex br) {
    // Preserve painter order: only adjacent faces using the same texture may batch.
    if (batches.empty() || batches.back().texture_id != texture)
      batches.push_back({texture, static_cast<std::uint32_t>(vertices.size()), 0});
    vertices.insert(vertices.end(), {tl, bl, tr, tr, bl, br});
    batches.back().vertex_count += 6;
  }
};

// Optimized Vulkan + SDL3 renderer scaffold.
// Ownership/lifetime: Renderer is non-copyable; shutdown() destroys GPU objects in reverse order.
class Renderer {
public:
  struct Config {
    std::string title = "facile";
    int width = 1280;
    int height = 720;
    bool vsync = true;
    bool enable_validation = false;
    std::uint32_t max_frames_in_flight = 2;
    // Debug draw used to validate the graphics pipeline; off by default so game frames stay clean.
    bool draw_test_triangle = false;
    // Horizon controller-core integration target: render extraction/consumes snapshots; this renderer owns GPU thread affinity.
  };

  explicit Renderer(Config config = {});
  ~Renderer();

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  bool init();
  void shutdown();

  // Poll SDL events; returns false on quit. `out_resized` set when window size changes.
  bool poll_events(bool& out_resized);

  // Clear + present. Returns false if swapchain needs recreate.
  bool render_clear(float r, float g, float b, float a, bool draw_test_geometry = false);

  // Clear + present the embedded triangle pipeline. Intended for smoke tests and demos.
  bool render_triangle();

  // Upload a presentation-built draw list and present it with the same pipeline.
  bool upload_vertices(const std::vector<DrawVertex>& vertices);
  bool render_draw_list(const DrawList& list);

  // Textured UI path used by the main menu. Slots are stable across resizes.
  bool upload_rgba_texture(std::uint32_t slot, const std::uint8_t* rgba,
                           std::uint32_t width, std::uint32_t height);
  bool render_ui(const UiDrawList& list);
  bool upload_panorama(std::uint32_t size, std::span<const std::uint8_t> rgba);
  void release_panorama();
  bool render_title(const UiDrawList& list, float yaw, float pitch,
                    std::vector<std::uint8_t>* capture = nullptr);
  bool render_world_ui(const DrawList& world, const UiDrawList& ui, const Mat4& mvp);

  static constexpr std::uint32_t kSkinLayer = 14, kWaterLayer = kSkinLayer + 1,
                                 kVineLayer = kWaterLayer + 1,
                                 kOakLogLayer = kVineLayer + 7,
                                 kOakLogTopLayer = kOakLogLayer + 1,
                                 kOakLeavesLayer = kOakLogTopLayer + 1,
                                 kPlanksLayer = kOakLeavesLayer + 1,
                                  kCraftingTableTopLayer = kPlanksLayer + 1,
                                  kCraftingTableSideLayer = kCraftingTableTopLayer + 1,
                                   kCoalOreLayer = kCraftingTableSideLayer + 1,
                                   kIronOreLayer = kCoalOreLayer + 1,
                                   kCobblestoneLayer = kIronOreLayer + 1,
                                   kWorldLayers = kCobblestoneLayer + 1;
  bool upload_world_atlas(std::uint32_t side, std::span<const std::uint8_t> pixels,
                          WaterSprites water);
  bool render_world(std::span<const ChunkView> chunks, const Camera& eye, std::uint64_t tick,
                    const UiDrawList& ui, std::span<const WorldVertex> player = {},
                    std::vector<std::uint8_t>* capture = nullptr);

  // Capture requires ownership of an acquired swapchain image.
  bool readback_rgba(std::vector<std::uint8_t>& out_rgba);

  // Recreate swapchain after resize.
  bool recreate_swapchain();
  bool set_vsync(bool enabled) {
    if (config_.vsync == enabled) return true;
    config_.vsync = enabled;
    return recreate_swapchain();
  }

  [[nodiscard]] bool initialized() const { return initialized_; }
  // Successfully presented frames since init (renderer-counted, not app loop iterations).
  [[nodiscard]] std::uint64_t rendered_frame_count() const { return rendered_frames_; }
  [[nodiscard]] SDL_Window* window() const { return window_; }
  [[nodiscard]] const Config& config() const { return config_; }
  [[nodiscard]] std::uint32_t width() const { return width_; }
  [[nodiscard]] std::uint32_t height() const { return height_; }

  // Accessors for future optimized draw path.
  [[nodiscard]] VkDevice device() const { return device_; }
  [[nodiscard]] VkPhysicalDevice physical_device() const { return physical_device_; }
  [[nodiscard]] VkQueue graphics_queue() const { return graphics_queue_; }
  [[nodiscard]] VkRenderPass render_pass() const { return render_pass_; }
  [[nodiscard]] VkCommandPool command_pool() const { return command_pool_; }

private:
  static constexpr std::uint32_t kMaxUiVertices = 32768;
  static constexpr VkDeviceSize kUiVertexBufferSize = kMaxUiVertices * sizeof(UiVertex);
  // The player shares the coherent, per-frame upload buffer with the HUD.
  static constexpr VkDeviceSize kPlayerBytes = 13 * 36 * sizeof(WorldVertex);
  std::uint32_t player_count_ = 0;
  struct WorldFrame {
    Mat4 vp;
    std::array<float, 4> eye_time, fog, sky, sun;
  };
  static_assert(sizeof(WorldFrame) == 128);
  struct MeshBuffer {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    std::uint32_t count{}, revision{}, opaque{};
    std::uint64_t hash{};
    ChunkBounds bounds{};
    bool present{};
  };
  std::map<std::pair<std::int32_t, std::int32_t>, MeshBuffer> meshes_;
  std::array<float, 3> target_center_{};
  WaterSprites water_sprites_{};
  std::array<float, 3> water_slots_{};
  VkPipeline terrain_pipeline_{}, sky_pipeline_{}, water_pipeline_{};
  VkPipelineLayout world_layout_{};
  bool create_world_pipelines();
  void destroy_world_pipelines();
  void free_mesh(MeshBuffer& mesh);
  bool update_mesh(const ChunkView& chunk, MeshBuffer& mesh);
  void draw_world(VkCommandBuffer cmd, const WorldFrame& frame);
  bool create_instance();
  bool create_surface();
  bool pick_physical_device();
  bool create_device();
  bool create_swapchain();
  void destroy_swapchain();
  bool create_render_pass();
  bool create_graphics_pipeline();
  void destroy_graphics_pipeline();
  bool create_vertex_buffer();
  void destroy_vertex_buffer();
  bool render_frame(float r, float g, float b, float a, bool draw_test_geometry,
                    const UiDrawList* ui, const Mat4& mvp,
                    const camera::GlmMat4* panorama = nullptr,
                    std::vector<std::uint8_t>* capture = nullptr,
                    const WorldFrame* world = nullptr);
  bool upload_texture(std::uint32_t slot, const std::uint8_t* rgba,
                      std::uint32_t width, std::uint32_t height);
  bool create_ui_resources();
  bool create_ui_pipeline();
  void destroy_ui_pipeline();
  void destroy_ui_resources();
  bool upload_ui_vertices(const UiDrawList& list);
  bool create_framebuffers();
  bool create_command_pool_and_buffers();
  bool create_sync_objects();
  void cleanup_swapchain();

  Config config_;
  SDL_Window* window_ = nullptr;
  bool initialized_ = false;
  std::uint64_t rendered_frames_ = 0;
  std::uint32_t last_image_index_ = 0;
  bool readback_supported_ = false;

  std::uint32_t width_ = 0;
  std::uint32_t height_ = 0;

  VkInstance instance_ = VK_NULL_HANDLE;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue graphics_queue_ = VK_NULL_HANDLE;
  std::uint32_t graphics_family_ = 0;

  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  VkFormat swapchain_format_ = VK_FORMAT_UNDEFINED;
  VkExtent2D swapchain_extent_{};
  std::vector<VkImage> swapchain_images_;
  std::vector<VkImageView> swapchain_image_views_;
  std::vector<VkFramebuffer> framebuffers_;
  VkRenderPass render_pass_ = VK_NULL_HANDLE;
  VkImage depth_image_ = VK_NULL_HANDLE;
  VkDeviceMemory depth_memory_ = VK_NULL_HANDLE;
  VkImageView depth_view_ = VK_NULL_HANDLE;
  VkFormat depth_format_ = VK_FORMAT_D32_SFLOAT;

  VkShaderModule vertex_shader_ = VK_NULL_HANDLE;
  VkShaderModule fragment_shader_ = VK_NULL_HANDLE;
  VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
  VkPipeline graphics_pipeline_ = VK_NULL_HANDLE;
  VkBuffer vertex_buffer_ = VK_NULL_HANDLE;
  VkDeviceMemory vertex_memory_ = VK_NULL_HANDLE;
  std::uint32_t vertex_count_ = 0;

  struct BoundTexture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
  };
  static constexpr std::uint32_t kMaxUiTextures = 16;
  static constexpr std::uint32_t kCubeSlot = kMaxUiTextures;
  static constexpr std::uint32_t kWorldSlot = kMaxUiTextures + 1;
  static constexpr std::uint32_t kMenuCube = kWorldSlot + 1;
  static constexpr std::uint32_t kBlurSlot = kMenuCube + 1;
  static constexpr std::uint32_t kTextureSlots = kBlurSlot + 2;
  VkImageView menu_cube_view_{};
  VkRenderPass blur_pass_{}, scene_pass_{};
  VkPipeline blur_pipeline_{}, composite_pipeline_{}, menu_cube_pipeline_{};
  VkFramebuffer blur_buffers_[2]{}, scene_buffer_{};
  VkImageView scene_view_{};
  bool create_menu_buffers();
  void destroy_menu_buffers();
  void bind_sampled_image(std::uint32_t slot, VkImageView view, VkSampler sampler);
  void filter_menu(VkCommandBuffer cmd, VkRenderPassBeginInfo rp, const UiDrawList& ui, bool flip_y);
  VkSampler panorama_sampler_ = VK_NULL_HANDLE;
  VkPipeline panorama_pipeline_ = VK_NULL_HANDLE;
  std::vector<BoundTexture> ui_textures_;
  std::vector<VkDescriptorSet> ui_descriptor_sets_;
  VkDescriptorSetLayout ui_descriptor_layout_ = VK_NULL_HANDLE;
  VkDescriptorPool ui_descriptor_pool_ = VK_NULL_HANDLE;
  VkSampler ui_sampler_ = VK_NULL_HANDLE;
  VkShaderModule ui_vertex_shader_ = VK_NULL_HANDLE;
  VkShaderModule ui_fragment_shader_ = VK_NULL_HANDLE;
  VkPipelineLayout ui_pipeline_layout_ = VK_NULL_HANDLE;
  VkPipeline ui_pipeline_ = VK_NULL_HANDLE;
  VkBuffer ui_vertex_buffer_ = VK_NULL_HANDLE;
  VkDeviceMemory ui_vertex_memory_ = VK_NULL_HANDLE;
  void* ui_vertex_data_ = nullptr;

  VkCommandPool command_pool_ = VK_NULL_HANDLE;
  std::vector<VkCommandBuffer> command_buffers_;

  std::vector<VkSemaphore> image_available_;
  std::vector<VkSemaphore> render_finished_;
  std::vector<VkFence> in_flight_;
  std::uint32_t current_frame_ = 0;
};

} // namespace facile::renderer
