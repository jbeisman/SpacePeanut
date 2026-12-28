#include "particle_sort.hh"
#include "parallel_utils.hh"
#include <algorithm>
#include <cstdint>

namespace {

constexpr int BIN_CAP = 32;

inline std::size_t chunk_begin(std::size_t n, int c, int nchunks) {
  return n * static_cast<std::size_t>(c) / static_cast<std::size_t>(nchunks);
}

inline int bin_index(float v, float hi) {
  if (!(v > 0.0f)) return 0;
  if (!(v < hi)) return static_cast<int>(hi);
  return static_cast<int>(v);
}

}

void sort_particles_by_cell(const float GMAX, const int NGRID,
                            std::vector<std::array<float, 3>> &pPos,
                            std::vector<std::array<float, 3>> &pVel,
                            std::vector<std::array<float, 3>> &pAcc,
                            SortBuffers &buf) {
  const std::size_t n = pPos.size();
  if (n == 0) return;

  const int nb = std::max(1, std::min(NGRID, BIN_CAP));
  const std::size_t nbins = static_cast<std::size_t>(nb) * nb * nb;
  const int nchunks = worker_count();
  const float scale = static_cast<float>(nb) / GMAX;
  const float hi = static_cast<float>(nb - 1);

  buf.key.resize(n);
  buf.hist.resize(nbins * nchunks);
  buf.range_total.resize(nchunks + 1);
  buf.pos.resize(n);
  buf.vel.resize(n);
  buf.acc.resize(pAcc.size());

  const bool sort_acc = !pAcc.empty();
  uint32_t *const key = buf.key.data();
  uint32_t *const hist = buf.hist.data();
  uint32_t *const range_total = buf.range_total.data();

  parallel_for_index(nchunks, [&](int c) {
    uint32_t *const h = hist + static_cast<std::size_t>(c) * nbins;
    std::fill(h, h + nbins, 0u);
    const std::size_t pe = chunk_begin(n, c + 1, nchunks);
    for (std::size_t p = chunk_begin(n, c, nchunks); p < pe; ++p) {
      const auto &x = pPos[p];
      const int i = bin_index(x[0] * scale, hi);
      const int j = bin_index(x[1] * scale, hi);
      const int k = bin_index(x[2] * scale, hi);
      const uint32_t b = (static_cast<uint32_t>(i) * nb + j) * nb + k;
      key[p] = b;
      ++h[b];
    }
  });

  parallel_for_index(nchunks, [&](int c) {
    const std::size_t be = chunk_begin(nbins, c + 1, nchunks);
    uint32_t sum = 0;
    for (int s = 0; s < nchunks; ++s) {
      const uint32_t *const hs = hist + static_cast<std::size_t>(s) * nbins;
      for (std::size_t b = chunk_begin(nbins, c, nchunks); b < be; ++b) {
        sum += hs[b];
      }
    }
    range_total[c + 1] = sum;
  });

  range_total[0] = 0;
  for (int c = 0; c < nchunks; ++c) {
    range_total[c + 1] += range_total[c];
  }

  parallel_for_index(nchunks, [&](int c) {
    const std::size_t be = chunk_begin(nbins, c + 1, nchunks);
    uint32_t run = range_total[c];
    for (std::size_t b = chunk_begin(nbins, c, nchunks); b < be; ++b) {
      for (int s = 0; s < nchunks; ++s) {
        uint32_t &slot = hist[static_cast<std::size_t>(s) * nbins + b];
        const uint32_t count = slot;
        slot = run;
        run += count;
      }
    }
  });

  parallel_for_index(nchunks, [&](int c) {
    uint32_t *const h = hist + static_cast<std::size_t>(c) * nbins;
    const std::size_t pe = chunk_begin(n, c + 1, nchunks);
    for (std::size_t p = chunk_begin(n, c, nchunks); p < pe; ++p) {
      const uint32_t d = h[key[p]]++;
      buf.pos[d] = pPos[p];
      buf.vel[d] = pVel[p];
      if (sort_acc) buf.acc[d] = pAcc[p];
    }
  });

  pPos.swap(buf.pos);
  pVel.swap(buf.vel);
  pAcc.swap(buf.acc);
}
