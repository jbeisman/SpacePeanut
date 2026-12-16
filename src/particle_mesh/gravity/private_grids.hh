#pragma once

#include <array>
#include <cstddef>
#include <vector>

class ZeroedBuffer {
public:
  ZeroedBuffer() = default;
  ZeroedBuffer(const ZeroedBuffer &) = delete;
  ZeroedBuffer &operator=(const ZeroedBuffer &) = delete;
  ZeroedBuffer(ZeroedBuffer &&other) noexcept;
  ZeroedBuffer &operator=(ZeroedBuffer &&other) noexcept;
  ~ZeroedBuffer() { reset(); }

  float *get() const { return ptr; }

  void allocate(std::size_t count);
  void reset();

private:
  float *ptr = nullptr;
  std::size_t bytes = 0;
};

struct PrivateGrids {
  ZeroedBuffer data;
  int ng = 0;
  int nchunks = 0;
  std::vector<std::array<int, 2>> span;
  std::vector<unsigned char> released;
  std::vector<int> summed;
};
