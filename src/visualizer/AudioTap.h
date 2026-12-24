// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

struct pw_thread_loop;

namespace ember {

// Captures what this process's mpv plays, for the music visualization.
//
// libmpv hands out no audio samples, so the tap listens in PipeWire: it opens
// a mono capture stream that WirePlumber leaves unconnected, finds the output
// streams owned by this process (mpv's), and links their ports to its input
// itself, the way pw-link does. PipeWire mixes the channels into the one
// port. Links come and go with mpv's stream (a new song format can reopen
// it); the tap follows through the registry.
//
// start() and stop() run on the GUI thread; PipeWire calls back on the tap's
// own loop thread. read() may be called from any thread.
class AudioTap {
 public:
  static constexpr int kRate = 48000;

  AudioTap();
  ~AudioTap();
  AudioTap(const AudioTap&) = delete;
  AudioTap& operator=(const AudioTap&) = delete;

  // False when PipeWire is not reachable; the visualization then stays flat.
  bool start();
  void stop();
  bool running() const { return loop_ != nullptr; }

  // Appends the mono samples captured after |cursor| (at most the last
  // kBufferFrames of them) to |out| and moves |cursor| past them. Each
  // sample is the mean of mpv's channels. A fresh cursor of 0 starts at the
  // oldest sample still held.
  void read(uint64_t& cursor, std::vector<float>& out);

  struct State;

 private:
  static constexpr size_t kBufferFrames = 16384;

  pw_thread_loop* loop_ = nullptr;
  State* state_ = nullptr;

  // Written on the loop thread, read by read().
  std::mutex mutex_;
  std::vector<float> ring_ = std::vector<float>(kBufferFrames);
  uint64_t written_ = 0;

  friend struct TapCallbacks;
  void append(const float* samples, size_t count, float gain);
};

}  // namespace ember
