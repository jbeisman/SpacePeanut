#include "fftw3f_util.hh"

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>

int main(int argc, char **argv) {
  if (argc != 2) {
    std::cerr << "usage: " << argv[0] << " <output directory>\n";
    return EXIT_FAILURE;
  }

  try {
    const std::filesystem::path output =
        std::filesystem::path(argv[1]) / fft_util::wisdom_file_name();
    if (std::filesystem::exists(output)) {
      return EXIT_SUCCESS;
    }
    std::filesystem::create_directories(output.parent_path());
    fft_util::measure_wisdom(output);
    std::cout << "Wrote FFTW wisdom to " << output << std::endl;
  } catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
