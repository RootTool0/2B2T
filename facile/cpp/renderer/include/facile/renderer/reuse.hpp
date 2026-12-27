#pragma once

// Reusable renderer objects from gfx/reuse.rs. The cache is deliberately
// independent of Vulkan descriptors: callers provide the descriptor's stable
// debug text and the object factory.

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

namespace facile::renderer {

template <typename T>
class Kept {
 public:
  Kept() = default;
  Kept(const Kept&) = delete;
  Kept& operator=(const Kept&) = delete;

  template <typename Make>
  [[nodiscard]] T get(std::string key, std::uint32_t generation, Make&& make) {
    {
      std::scoped_lock lock(mutex_);
      const auto found = objects_.find(key);
      if (found != objects_.end()) {
        found->second.used = generation;
        return found->second.object;
      }
    }

    // Match Rust's contract: compilation or object creation happens outside
    // the cache lock, so a slow driver cannot block unrelated cache access.
    T object = std::invoke(std::forward<Make>(make));
    {
      std::scoped_lock lock(mutex_);
      objects_.insert_or_assign(std::move(key), Entry{object, generation});
    }
    return object;
  }

  void keep_only(std::uint32_t generation) {
    std::scoped_lock lock(mutex_);
    for (auto it = objects_.begin(); it != objects_.end();) {
      if (it->second.used != generation) {
        it = objects_.erase(it);
      } else {
        ++it;
      }
    }
  }

  [[nodiscard]] std::size_t size() const {
    std::scoped_lock lock(mutex_);
    return objects_.size();
  }

 private:
  struct Entry {
    T object;
    std::uint32_t used = 0;
  };
  mutable std::mutex mutex_;
  std::unordered_map<std::string, Entry> objects_;
};

class ReuseCache {
 public:
  [[nodiscard]] std::uint32_t begin() {
    return generation_.fetch_add(1, std::memory_order_relaxed) + 1;
  }

  void finish(std::uint32_t generation) {
    shaders_.keep_only(generation);
    bind_group_layouts_.keep_only(generation);
    pipeline_layouts_.keep_only(generation);
    render_pipelines_.keep_only(generation);
  }

  [[nodiscard]] std::size_t size() const {
    return shaders_.size() + bind_group_layouts_.size() +
           pipeline_layouts_.size() + render_pipelines_.size();
  }

  template <typename Make>
  [[nodiscard]] std::shared_ptr<void> get_shader(std::string key, Make&& make) {
    return shaders_.get(std::move(key), current(), std::forward<Make>(make));
  }

  template <typename Make>
  [[nodiscard]] std::shared_ptr<void> get_bind_group_layout(std::string key, Make&& make) {
    return bind_group_layouts_.get(std::move(key), current(), std::forward<Make>(make));
  }

  template <typename Make>
  [[nodiscard]] std::shared_ptr<void> get_pipeline_layout(std::string key, Make&& make) {
    return pipeline_layouts_.get(std::move(key), current(), std::forward<Make>(make));
  }

  template <typename Make>
  [[nodiscard]] std::shared_ptr<void> get_render_pipeline(std::string key, Make&& make) {
    return render_pipelines_.get(std::move(key), current(), std::forward<Make>(make));
  }

 private:
  [[nodiscard]] std::uint32_t current() const {
    return generation_.load(std::memory_order_relaxed);
  }

  // The four stores intentionally use std::shared_ptr. Vulkan handles are
  // cheap value types, while shared ownership also supports custom wrapper
  // objects whose destruction must happen after the cache entry is removed.
  Kept<std::shared_ptr<void>> shaders_;
  Kept<std::shared_ptr<void>> bind_group_layouts_;
  Kept<std::shared_ptr<void>> pipeline_layouts_;
  Kept<std::shared_ptr<void>> render_pipelines_;
  std::atomic<std::uint32_t> generation_{0};
};

} // namespace facile::renderer
