#include "particle_sort_impl.hh"
#include <omp.h>

int sort_chunk_count() { return omp_get_max_threads(); }

void for_each_chunk_par(const int nchunks, const std::function<void(int)> &fn) {
#pragma omp parallel for schedule(static, 1)
  for (int c = 0; c < nchunks; ++c) {
    fn(c);
  }
}
