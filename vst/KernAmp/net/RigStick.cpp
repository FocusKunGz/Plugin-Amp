// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "net/RigStick.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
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

// `script` in the background, so that it also outlives a host that quits; $1 = `dir`, $2 = the volume. One at a time, and of those that
// wait only the last one asked for: RM Link can be turned off, or the rig folder change, while the volume is still being made. Returns
// what `dir`/done says when this one is through.
std::string run(const std::string& dir, const std::string& script) {
  const std::string me = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
  std::ofstream(dir + "/want") << me;
  std::string all = "( i=0; until mkdir \"$1/lock\" || [ $((i+=1)) -gt 300 ]; do sleep .2; done; [ \"$(cat \"$1/want\")\" = " + me +
                    " ] && { " + script + "; echo " + me + " > \"$1/done\"; }; rmdir \"$1/lock\" ) >/dev/null 2>&1 &";
  std::string d = dir, volume = std::string("/Volumes/") + RigStick::kName;
  char* argv[] = {(char*)"sh", (char*)"-c", &all[0], (char*)"sh", &d[0], &volume[0], nullptr};
  pid_t pid;
  if (posix_spawn(&pid, "/bin/sh", nullptr, nullptr, argv, environ) == 0) waitpid(pid, nullptr, 0);
  return me;
}

}  // namespace

const char* const RigStick::kName = "KernAmp Rigs";

bool RigStick::Mounted() const {
  std::error_code ec;
  return done() && fs::exists(std::string("/Volumes/") + kName, ec);   // macOS removes the folder with the volume
}

bool RigStick::done() const {
  std::string last;
  std::ifstream(m_dir + "/done") >> last;
  return last == m_script;
}

void RigStick::Plug(const std::string& library) {
  std::error_code ec;
  const fs::path dir = m_dir, shared = dir / "Shared", root = dir / "Image";
  fs::remove_all(shared, ec);
  fs::create_directories(shared, ec);
  copyAll(library, shared, {".kipr", ".krig", ".kipf", ".kperformance"});
  copyAll(fs::path(library) / "Performances", shared, {".kipf"});
  if (fs::read_symlink(root / "Shared", ec) != shared) {   // the image never changes, so it is made once (or again after a move to another home folder)
    fs::remove(dir / "stick.dmg", ec);
    fs::remove_all(root, ec);
    for (const char* d : {"OS Update", "Backups"}) fs::create_directories(root / d, ec);
    fs::create_directory_symlink(shared, root / "Shared", ec);
  }
  // Detached first: Rig Manager reads a volume once, when it finds it. -force: read-only, there is nothing to lose.
  // The ram disk: Rig Manager looks for volumes at the moment a disk appears or goes, and ours appears before it is mounted (30 ms, seen
  // on macOS 26). Another disk that goes away makes it look again.
  m_script = run(m_dir, "hdiutil detach \"$2\" -force; "
                        "[ -f \"$1/stick.dmg\" ] || { hdiutil create -ov -fs HFS+ -volname \"${2##*/}\" -srcfolder \"$1/Image\" \"$1/new.dmg\" && "
                        "mv \"$1/new.dmg\" \"$1/stick.dmg\"; }; "
                        "if hdiutil attach -noverify \"$1/stick.dmg\"; then hdiutil detach $(hdiutil attach -nomount ram://2048); else rm \"$1/stick.dmg\"; fi");
  m_in = true;
  m_plugged = std::chrono::steady_clock::now();
}

void RigStick::Unplug() {
  if (m_in) m_script = run(m_dir, "hdiutil detach \"$2\" -force");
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
