#include "webgpu_timer.hh"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace {
constexpr std::size_t SLOT_COUNT = 8;
}

WebGPUTimer::WebGPUTimer(const WebGPUContext &context, std::uint32_t capacity) : capacity(capacity) {
  if (!context.has_timestamps) {
    return;
  }
  wgpu::QuerySetDescriptor queries{};
  queries.type = wgpu::QueryType::Timestamp;
  queries.count = 2 * capacity;
  wgpu::BufferDescriptor resolved{};
  resolved.size = queries.count * sizeof(std::uint64_t);
  resolved.usage = wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc;
  wgpu::BufferDescriptor readback{};
  readback.size = resolved.size;
  readback.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
  for (std::size_t i = 0; i < SLOT_COUNT; ++i) {
    auto slot = std::make_shared<Slot>();
    slot->queries = context.device.CreateQuerySet(&queries);
    slot->resolved = context.device.CreateBuffer(&resolved);
    slot->readback = context.device.CreateBuffer(&readback);
    this->slots.push_back(std::move(slot));
  }
}

std::vector<std::vector<PassTime>> WebGPUTimer::collect() {
  std::vector<std::vector<PassTime>> result;
  for (const std::shared_ptr<Slot> &slot : this->slots) {
    if (slot->state == State::Mapped) {
      if (const auto *ticks = static_cast<const std::uint64_t *>(slot->readback.GetConstMappedRange())) {
        std::vector<PassTime> &times = result.emplace_back();
        const std::uint64_t origin = *std::min_element(ticks, ticks + 2 * slot->tags.size());
        for (std::size_t i = 0; i < slot->tags.size(); ++i) {
          const std::uint64_t first = ticks[2 * i];
          const std::uint64_t last = std::max(first, ticks[2 * i + 1]);
          times.push_back({slot->tags[i], static_cast<double>(first - origin) * 1e-6, static_cast<double>(last - origin) * 1e-6});
        }
      }
      slot->readback.Unmap();
      slot->state = State::Free;
    } else if (slot->state == State::Resolved) {
      slot->state = State::Mapping;
      slot->readback.MapAsync(wgpu::MapMode::Read, 0, slot->readback.GetSize(), wgpu::CallbackMode::AllowProcessEvents,
                              [slot](wgpu::MapAsyncStatus status, wgpu::StringView) {
                                slot->state = status == wgpu::MapAsyncStatus::Success ? State::Mapped : State::Free;
                              });
    }
  }
  return result;
}

void WebGPUTimer::begin() {
  const auto free = std::find_if(this->slots.begin(), this->slots.end(), [](const auto &slot) { return slot->state == State::Free; });
  this->active = free == this->slots.end() ? nullptr : *free;
  if (this->active) {
    this->active->tags.clear();
  }
}

std::optional<wgpu::PassTimestampWrites> WebGPUTimer::time_pass(std::uint32_t tag) {
  if (!this->active || this->active->tags.size() >= this->capacity) {
    return std::nullopt;
  }
  wgpu::PassTimestampWrites writes{};
  writes.querySet = this->active->queries;
  writes.beginningOfPassWriteIndex = static_cast<std::uint32_t>(2 * this->active->tags.size());
  writes.endOfPassWriteIndex = writes.beginningOfPassWriteIndex + 1;
  this->active->tags.push_back(tag);
  return writes;
}

void WebGPUTimer::resolve(const wgpu::CommandEncoder &encoder) {
  const std::shared_ptr<Slot> slot = std::exchange(this->active, nullptr);
  if (!slot || slot->tags.empty()) {
    return;
  }
  const std::uint32_t count = static_cast<std::uint32_t>(2 * slot->tags.size());
  encoder.ResolveQuerySet(slot->queries, 0, count, slot->resolved, 0);
  encoder.CopyBufferToBuffer(slot->resolved, 0, slot->readback, 0, count * sizeof(std::uint64_t));
  slot->state = State::Resolved;
}
