#pragma once
#include <map>
#include <mutex>
#include <vector>
#include <cstdint>
#include <algorithm>
#include <string>
class KemperCore;
struct Shadow {
  std::map<int, int> v;
  std::map<int, std::vector<uint8_t>> blob;
  std::map<int, int> other;
  std::map<int, std::vector<std::string>> hist;
  long n = 0;
  int bad = 0, frame = 0;
  size_t frames = 0;
  std::vector<uint8_t> toArm;
};
Shadow shadowOf(const KemperCore*);
