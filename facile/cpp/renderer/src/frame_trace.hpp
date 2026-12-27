#pragma once

#include <SDL3/SDL.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdint>

namespace facile::renderer {
// Set FACILE_FRAME_TRACE=1 for a local CSV. Intervals end at the return from
// vkQueuePresentKHR; compositor drops and scanout require external telemetry.
class FrameTrace {
  using Clock = std::chrono::steady_clock;
  std::FILE* file_ = nullptr;
  Clock::time_point previous_{}, start_{}, mark_{};
  double acquire_ = 0, submit_ = 0, present_ = 0, interval_ = 0;
  std::uint64_t frame_ = 0;
  static double milliseconds(Clock::duration elapsed) {
    return std::chrono::duration<double, std::milli>(elapsed).count();
  }
public:
  FrameTrace() {
    auto* enabled = SDL_getenv("FACILE_FRAME_TRACE");
    if (!enabled || std::strcmp(enabled, "1") != 0) return;
#ifdef _MSC_VER
    fopen_s(&file_, "facile_frames.csv", "wbx");
#else
    file_ = std::fopen("facile_frames.csv", "wbx");
#endif
    if (!file_) {
      SDL_Log("Could not create facile_frames.csv (existing files are preserved)");
      return;
    }
    std::fputs("frame,world,interval_ms,acquire_ms,record_submit_ms,present_ms,fence_ms,result\n", file_);
  }
  FrameTrace(const FrameTrace&) = delete;
  FrameTrace& operator=(const FrameTrace&) = delete;
  ~FrameTrace() { if (file_) std::fclose(file_); }
  void begin() {
    if (file_) start_ = Clock::now();
  }
  void acquired() {
    if (!file_) return;
    mark_ = Clock::now();
    acquire_ = milliseconds(mark_ - start_);
  }
  void submitted() {
    if (!file_) return;
    const auto now = Clock::now();
    submit_ = milliseconds(now - mark_);
    mark_ = now;
  }
  void presented() {
    if (!file_) return;
    const auto now = Clock::now();
    present_ = milliseconds(now - mark_);
    interval_ = frame_ ? milliseconds(now - previous_) : 0;
    previous_ = mark_ = now;
  }
  void finish(bool world, int result) {
    if (!file_) return;
    const auto fence = milliseconds(Clock::now() - mark_);
    std::fprintf(file_, "%llu,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%d\n",
                 static_cast<unsigned long long>(++frame_), static_cast<int>(world),
                 interval_, acquire_, submit_, present_, fence, result);
  }
};
} // namespace facile::renderer
