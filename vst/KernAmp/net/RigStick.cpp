// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "net/RigStick.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <utime.h>
#include <vector>

extern char** environ;

namespace fs = std::filesystem;

namespace kernamp {

namespace {

constexpr time_t kOurs = 946684801;   // 2000-01-01 00:00:01: the file time of everything in Shared that is not new

bool markOurs(const fs::path& p) {
  const utimbuf t{kOurs, kOurs};
  return utime(p.c_str(), &t) == 0;
}

void copyAll(const fs::path& from, const fs::path& to, const std::vector<std::string>& extensions) {
  std::error_code ec;
  for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path& p = it->path();
    std::string x = p.extension().string();
    for (char& c : x) c = (char)tolower((unsigned char)c);
    if (p.filename().string()[0] == '.' || std::find(extensions.begin(), extensions.end(), x) == extensions.end()) continue;
    std::error_code no;
    const fs::path copy = to / p.filename();
    if (fs::copy_file(p, copy, no) && !markOurs(copy)) fs::remove(copy, no);
  }
}

// `script` with $1.. = args, in the background: this returns at once, and the script outlives a host that quits
void shell(const std::string& script, std::vector<std::string> args) {
  const std::string all = "( " + script + " ) >/dev/null 2>&1 &";
  std::vector<char*> argv{(char*)"sh", (char*)"-c", (char*)all.c_str(), (char*)"sh"};
  for (auto& a : args) argv.push_back(&a[0]);
  argv.push_back(nullptr);
  pid_t pid;
  if (posix_spawn(&pid, "/bin/sh", nullptr, nullptr, argv.data(), environ) == 0) waitpid(pid, nullptr, 0);
}

}  // namespace

const char* const RigStick::kName = "KernAmp Rigs";

bool RigStick::Mounted() const {
  std::error_code ec;
  return fs::exists(std::string("/Volumes/") + kName, ec);   // macOS removes the folder with the volume
}

void RigStick::Plug(const std::string& library) {
  std::error_code ec;
  const fs::path dir = m_dir, shared = dir / "Shared", root = dir / "Image";
  fs::remove_all(shared, ec);
  fs::create_directories(shared, ec);
  copyAll(library, shared, {".kipr", ".krig", ".kipf", ".kperformance"});
  copyAll(fs::path(library) / "Performances", shared, {".kipf"});
  fs::remove_all(root, ec);
  for (const char* d : {"OS Update", "Backups"}) fs::create_directories(root / d, ec);
  fs::create_directory_symlink(shared, root / "Shared", ec);
  // detached first: Rig Manager reads a volume once, when it appears. -force: read-only, there is nothing to lose
  shell("hdiutil detach \"$1\" -force; hdiutil create -ov -fs HFS+ -volname \"$2\" -srcfolder \"$3\" \"$4\" && hdiutil attach \"$4\"",
        {std::string("/Volumes/") + kName, kName, root.string(), (dir / "stick.dmg").string()});
  m_in = true;
  m_plugged = std::chrono::steady_clock::now();
}

void RigStick::Unplug() {
  if (m_in) shell("hdiutil detach \"$1\" -force", {std::string("/Volumes/") + kName});
  m_in = false;
}

std::string RigStick::TakeNew() {
  const fs::path shared = fs::path(m_dir) / "Shared", in = fs::path(m_dir) / "New";
  bool any = false;
  std::error_code ec, no;
  for (fs::directory_iterator it(shared, ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path& p = it->path();
    struct stat st;
    if (p.filename().string()[0] == '.' || lstat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
    if (st.st_mtime == kOurs || time(nullptr) - st.st_ctime < 2) continue;
    if (!any) { fs::remove_all(in, no); fs::create_directories(in, no); }
    any = true;
    fs::copy_file(p, in / p.filename(), no);
    if (!markOurs(p)) fs::remove(p, no);   // taken once only
  }
  return any ? in.string() : std::string();
}

}  // namespace kernamp
