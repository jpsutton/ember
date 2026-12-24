// SPDX-License-Identifier: GPL-3.0-only

#include "AudioTap.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <unistd.h>

#include <QLoggingCategory>
#include <cstring>
#include <map>
#include <set>

Q_LOGGING_CATEGORY(lcTap, "ember.visualizer", QtInfoMsg)

namespace ember {

namespace {

const char* Lookup(const spa_dict* props, const char* key) { return props ? spa_dict_lookup(props, key) : nullptr; }

bool Equals(const char* value, const char* expected) { return value && std::strcmp(value, expected) == 0; }

uint32_t ToId(const char* value) { return value ? static_cast<uint32_t>(std::strtoul(value, nullptr, 10)) : SPA_ID_INVALID; }

}  // namespace

struct AudioTap::State {
  AudioTap* tap = nullptr;
  pw_context* context = nullptr;
  pw_core* core = nullptr;
  spa_hook core_listener{};
  pw_registry* registry = nullptr;
  spa_hook registry_listener{};
  pw_stream* stream = nullptr;
  spa_hook stream_listener{};

  // Everything below lives on the loop thread.
  uint32_t own_node = SPA_ID_INVALID;
  std::map<uint32_t, bool> client_is_ours;    // client id -> same process
  std::set<uint32_t> source_nodes;            // this process's output streams
  std::map<uint32_t, uint32_t> output_ports;  // port id -> node id
  std::map<uint32_t, uint32_t> input_ports;   // port id -> node id
  std::map<uint32_t, pw_proxy*> links;        // output port id -> link
  float gain = 1.0f;

  uint32_t ownInputPort() const {
    for (const auto& [port, node] : input_ports) {
      if (node == own_node) return port;
    }
    return SPA_ID_INVALID;
  }

  // Links every output port of this process's streams to the tap's input.
  void linkAll() {
    const uint32_t input = ownInputPort();
    if (input == SPA_ID_INVALID) return;
    for (const auto& [port, node] : output_ports) {
      if (!source_nodes.count(node) || links.count(port)) continue;
      pw_properties* props = pw_properties_new(PW_KEY_OBJECT_LINGER, "false", nullptr);
      pw_properties_setf(props, PW_KEY_LINK_OUTPUT_NODE, "%u", node);
      pw_properties_setf(props, PW_KEY_LINK_OUTPUT_PORT, "%u", port);
      pw_properties_setf(props, PW_KEY_LINK_INPUT_NODE, "%u", own_node);
      pw_properties_setf(props, PW_KEY_LINK_INPUT_PORT, "%u", input);
      auto* link = static_cast<pw_proxy*>(
          pw_core_create_object(core, "link-factory", PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0));
      pw_properties_free(props);
      if (!link) {
        qCWarning(lcTap, "could not link port %u of node %u", port, node);
        continue;
      }
      links[port] = link;
      qCDebug(lcTap, "linked port %u of node %u", port, node);
    }
    updateGain();
  }

  // The input port sums the channels; this turns the sum into their mean.
  void updateGain() { gain = links.empty() ? 1.0f : 1.0f / static_cast<float>(links.size()); }

  void unlink(uint32_t port) {
    auto it = links.find(port);
    if (it == links.end()) return;
    pw_proxy_destroy(it->second);
    links.erase(it);
    updateGain();
  }
};

struct TapCallbacks {
  static void global(void* data, uint32_t id, uint32_t, const char* type, uint32_t, const spa_dict* props) {
    auto* s = static_cast<AudioTap::State*>(data);
    if (Equals(type, PW_TYPE_INTERFACE_Client)) {
      // Set by the server from the socket's credentials.
      s->client_is_ours[id] = ToId(Lookup(props, PW_KEY_SEC_PID)) == static_cast<uint32_t>(getpid());
    } else if (Equals(type, PW_TYPE_INTERFACE_Node)) {
      if (!Equals(Lookup(props, PW_KEY_MEDIA_CLASS), "Stream/Output/Audio")) return;
      const auto client = s->client_is_ours.find(ToId(Lookup(props, PW_KEY_CLIENT_ID)));
      const bool ours = (client != s->client_is_ours.end() && client->second) ||
                        ToId(Lookup(props, PW_KEY_APP_PROCESS_ID)) == static_cast<uint32_t>(getpid());
      if (!ours) return;
      s->source_nodes.insert(id);
      qCDebug(lcTap, "found output stream %u (%s)", id, Lookup(props, PW_KEY_NODE_NAME));
      s->linkAll();
    } else if (Equals(type, PW_TYPE_INTERFACE_Port)) {
      const uint32_t node = ToId(Lookup(props, PW_KEY_NODE_ID));
      const char* direction = Lookup(props, PW_KEY_PORT_DIRECTION);
      if (Equals(direction, "out") && !Equals(Lookup(props, PW_KEY_PORT_MONITOR), "true")) {
        s->output_ports[id] = node;
      } else if (Equals(direction, "in")) {
        s->input_ports[id] = node;
      }
      s->linkAll();
    }
  }

  static void globalRemove(void* data, uint32_t id) {
    auto* s = static_cast<AudioTap::State*>(data);
    s->client_is_ours.erase(id);
    s->source_nodes.erase(id);
    s->input_ports.erase(id);
    if (s->output_ports.erase(id)) s->unlink(id);
  }

  static void streamState(void* data, pw_stream_state, pw_stream_state state, const char* error) {
    auto* s = static_cast<AudioTap::State*>(data);
    if (state == PW_STREAM_STATE_ERROR) qCWarning(lcTap, "capture stream failed: %s", error ? error : "");
    const uint32_t node = pw_stream_get_node_id(s->stream);
    if (node != SPA_ID_INVALID && node != s->own_node) {
      s->own_node = node;
      s->linkAll();
    }
  }

  static void process(void* data) {
    auto* s = static_cast<AudioTap::State*>(data);
    pw_buffer* buffer = pw_stream_dequeue_buffer(s->stream);
    if (!buffer) return;
    const spa_data& d = buffer->buffer->datas[0];
    if (d.data && d.chunk && d.chunk->size > 0) {
      const auto* samples = static_cast<const float*>(SPA_PTROFF(d.data, d.chunk->offset, void));
      s->tap->append(samples, d.chunk->size / sizeof(float), s->gain);
    }
    pw_stream_queue_buffer(s->stream, buffer);
  }

  static void coreError(void*, uint32_t id, int, int res, const char* message) {
    qCWarning(lcTap, "PipeWire error on object %u: %s (%d)", id, message ? message : "", res);
  }
};

namespace {

// Filled in field by field: designated initializers would have to name
// every member to keep -Wextra quiet.
pw_registry_events RegistryEvents() {
  pw_registry_events events{};
  events.version = PW_VERSION_REGISTRY_EVENTS;
  events.global = TapCallbacks::global;
  events.global_remove = TapCallbacks::globalRemove;
  return events;
}

pw_stream_events StreamEvents() {
  pw_stream_events events{};
  events.version = PW_VERSION_STREAM_EVENTS;
  events.state_changed = TapCallbacks::streamState;
  events.process = TapCallbacks::process;
  return events;
}

pw_core_events CoreEvents() {
  pw_core_events events{};
  events.version = PW_VERSION_CORE_EVENTS;
  events.error = TapCallbacks::coreError;
  return events;
}

const pw_registry_events kRegistryEvents = RegistryEvents();
const pw_stream_events kStreamEvents = StreamEvents();
const pw_core_events kCoreEvents = CoreEvents();

}  // namespace

AudioTap::AudioTap() { pw_init(nullptr, nullptr); }

AudioTap::~AudioTap() { stop(); }

bool AudioTap::start() {
  if (loop_) return true;
  loop_ = pw_thread_loop_new("ember-tap", nullptr);
  if (!loop_) return false;
  state_ = new State;
  state_->tap = this;

  pw_thread_loop_lock(loop_);
  bool ok = false;
  state_->context = pw_context_new(pw_thread_loop_get_loop(loop_), nullptr, 0);
  if (state_->context) state_->core = pw_context_connect(state_->context, nullptr, 0);
  if (state_->core) {
    pw_core_add_listener(state_->core, &state_->core_listener, &kCoreEvents, state_);
    state_->registry = pw_core_get_registry(state_->core, PW_VERSION_REGISTRY, 0);
    pw_registry_add_listener(state_->registry, &state_->registry_listener, &kRegistryEvents, state_);

    // No AUTOCONNECT: WirePlumber leaves the stream alone, and the tap links
    // it to mpv's ports itself.
    state_->stream = pw_stream_new(state_->core, "Ember visualization",
                                   pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
                                                     PW_KEY_MEDIA_ROLE, "Music", PW_KEY_NODE_NAME,
                                                     "ember-visualization", PW_KEY_APP_NAME, "Ember", nullptr));
    pw_stream_add_listener(state_->stream, &state_->stream_listener, &kStreamEvents, state_);
    uint8_t pod[512];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(pod, sizeof(pod));
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = kRate;
    info.channels = 1;
    info.position[0] = SPA_AUDIO_CHANNEL_MONO;
    const spa_pod* params[] = {spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info)};
    ok = pw_stream_connect(state_->stream, PW_DIRECTION_INPUT, PW_ID_ANY, PW_STREAM_FLAG_MAP_BUFFERS, params, 1) == 0;
  }
  pw_thread_loop_unlock(loop_);

  if (!ok || pw_thread_loop_start(loop_) != 0) {
    qCWarning(lcTap, "PipeWire is not available; the visualization stays flat");
    stop();
    return false;
  }
  return true;
}

void AudioTap::stop() {
  if (!loop_) return;
  pw_thread_loop_stop(loop_);
  if (state_) {
    for (auto& [port, link] : state_->links) pw_proxy_destroy(link);
    state_->links.clear();
    if (state_->stream) {
      spa_hook_remove(&state_->stream_listener);
      pw_stream_destroy(state_->stream);
    }
    if (state_->registry) {
      spa_hook_remove(&state_->registry_listener);
      pw_proxy_destroy(reinterpret_cast<pw_proxy*>(state_->registry));
    }
    if (state_->core) {
      spa_hook_remove(&state_->core_listener);
      pw_core_disconnect(state_->core);
    }
    if (state_->context) pw_context_destroy(state_->context);
    delete state_;
    state_ = nullptr;
  }
  pw_thread_loop_destroy(loop_);
  loop_ = nullptr;
}

void AudioTap::append(const float* samples, size_t count, float gain) {
  std::lock_guard lock(mutex_);
  for (size_t i = 0; i < count; ++i) ring_[(written_++) % kBufferFrames] = samples[i] * gain;
}

void AudioTap::read(uint64_t& cursor, std::vector<float>& out) {
  std::lock_guard lock(mutex_);
  const uint64_t oldest = written_ > kBufferFrames ? written_ - kBufferFrames : 0;
  if (cursor < oldest || cursor > written_) cursor = oldest;
  for (; cursor < written_; ++cursor) out.push_back(ring_[cursor % kBufferFrames]);
}

}  // namespace ember
