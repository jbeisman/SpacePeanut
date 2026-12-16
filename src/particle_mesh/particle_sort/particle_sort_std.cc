#include "particle_sort_impl.hh"
#include "parallel_utils.hh"
#include <algorithm>
#include <thread>

int sort_chunk_count() {
  return static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
}

void for_each_chunk_par(const int nchunks, const std::function<void(int)> &fn) {
  parallel_for_chunks(static_cast<std::size_t>(nchunks),
                      [&fn](std::size_t b, std::size_t e) {
                        for (std::size_t c = b; c < e; ++c) {
                          fn(static_cast<int>(c));
                        }
                      });
}
