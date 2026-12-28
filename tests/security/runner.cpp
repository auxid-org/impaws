// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Imports files one after the other, and says what became of each on stderr, between the reports of the sanitizers:
//
//   Runner <seconds per file> <format> <file with a path on each line> <first line>
//   Runner --load <model>
//
// It ends with the first file that breaks the library. compare.py then starts it again behind that file.

#include "target.hpp"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <sys/time.h>
#include <unistd.h>

namespace
{
  constexpr int TOO_SLOW = 99;

  extern "C" void stop(int)
  {
    _exit(TOO_SLOW);
  }

  auto set_seconds(long seconds) -> void
  {
    const itimerval timer{{0, 0}, {seconds, 0}};
    setitimer(ITIMER_PROF, &timer, nullptr);
  }
} // namespace

auto main(int argc, char **argv) -> int
{
  if (argc == 3 && std::strcmp(argv[1], "--load") == 0)
  {
    std::puts(load_model(argv[2]) ? "accepted" : "refused");
    return 0;
  }
  if (argc != 5)
    return 2;
  std::signal(SIGPROF, stop);
  const long seconds = std::atol(argv[1]);
  std::ifstream list(argv[3]);
  std::string path;
  for (int line = 0; std::getline(list, path); ++line)
  {
    if (line < std::atoi(argv[4]))
      continue;
    std::ifstream file(path, std::ios::binary);
    // The exact size, so that a read behind the end is noticed.
    std::vector<char> text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    text.shrink_to_fit();
    std::fprintf(stderr, "@begin %d\n", line);
    set_seconds(seconds);
    const bool is_accepted = import_model(reinterpret_cast<const std::uint8_t *>(text.data()), text.size(), argv[2]);
    set_seconds(0);
    std::fprintf(stderr, "@end %d %d\n", line, is_accepted ? 1 : 0);
  }
  return 0;
}
