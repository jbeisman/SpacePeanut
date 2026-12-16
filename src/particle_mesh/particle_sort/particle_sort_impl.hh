#pragma once

#include <functional>

int sort_chunk_count();
void for_each_chunk_par(const int nchunks, const std::function<void(int)> &fn);
