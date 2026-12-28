#pragma once

#include "webgpu_context.hh"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

struct PassTime {
  std::uint32_t tag;
  double begin_ms;
  double end_ms;
  double milliseconds() const { return this->end_ms - this->begin_ms; }
};

class WebGPUTimer {
public:
  WebGPUTimer(const WebGPUContext &context, std::uint32_t capacity);
  std::vector<std::vector<PassTime>> collect();
  void begin();
  std::optional<wgpu::PassTimestampWrites> time_pass(std::uint32_t tag);
  void resolve(const wgpu::CommandEncoder &encoder);

private:
  enum class State { Free, Resolved, Mapping, Mapped };
  struct Slot {
    wgpu::QuerySet queries;
    wgpu::Buffer resolved;
    wgpu::Buffer readback;
    std::vector<std::uint32_t> tags;
    State state{State::Free};
  };
  std::uint32_t capacity;
  std::vector<std::shared_ptr<Slot>> slots;
  std::shared_ptr<Slot> active;
};
