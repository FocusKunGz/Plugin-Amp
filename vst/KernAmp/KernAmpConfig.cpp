// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Andre Zaiats (Zamphenom)
// Copyright (C) 2026 KernAmp contributors (modifications)
//
// This program is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
// FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along with
// this program. If not, see <https://www.gnu.org/licenses/>.

#include "KernAmpConfig.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
  #include <direct.h>
  #define ZAM_MKDIR(p) _mkdir(p)
  #define ZAM_SEP '\\'
#else
  #include <sys/stat.h>
  #include <sys/types.h>
  #define ZAM_MKDIR(p) mkdir(p, 0755)
  #define ZAM_SEP '/'
#endif

namespace kernamp {

namespace {

// Create every path component of `dir` that doesn't exist yet. Best-effort: ignores
// "already exists" failures, doesn't treat them as errors.
void MakeDirsRecursive(const std::string& dir)
{
    std::string cur;
    for (size_t i = 0; i < dir.size(); ++i)
    {
        cur += dir[i];
        if (dir[i] == ZAM_SEP || i == dir.size() - 1)
        {
            if (cur.size() > 1)   // skip the bare root ("/" or "C:\")
                ZAM_MKDIR(cur.c_str());
        }
    }
}

std::string JsonEscape(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s)
    {
        switch (c)
        {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:   out += c;      break;
        }
    }
    return out;
}

// Finds "key": "value" and returns the unescaped value, or empty + found=false if the key
// isn't present. Deliberately tolerant of whitespace variations; not a general JSON parser.
std::string FindStringField(const std::string& json, const std::string& key, bool& found)
{
    found = false;
    const std::string needle = "\"" + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return {};
    p = json.find(':', p + needle.size());
    if (p == std::string::npos) return {};
    p = json.find('"', p);
    if (p == std::string::npos) return {};
    ++p;

    std::string out;
    while (p < json.size() && json[p] != '"')
    {
        if (json[p] == '\\' && p + 1 < json.size())
        {
            const char esc = json[p + 1];
            switch (esc)
            {
                case '\\': out += '\\'; break;
                case '"':  out += '"';  break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                default:   out += esc;  break;
            }
            p += 2;
        }
        else
        {
            out += json[p];
            ++p;
        }
    }
    found = true;
    return out;
}

// The config folder under the platform's settings root, for the given product folder name.
std::string ConfigPathFor(const char* winMacName, const char* linuxName)
{
#if defined(_WIN32)
    (void)linuxName;
    const char* appData = std::getenv("APPDATA");
    std::string base = appData ? appData : ".";
    return base + "\\" + winMacName + "\\config.json";
#elif defined(__APPLE__)
    (void)linuxName;
    const char* home = std::getenv("HOME");
    std::string base = home ? home : ".";
    return base + "/Library/Application Support/" + winMacName + "/config.json";
#else
    (void)winMacName;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"))
        return std::string(xdg) + "/" + linuxName + "/config.json";
    const char* home = std::getenv("HOME");
    std::string base = home ? home : ".";
    return base + "/.config/" + linuxName + "/config.json";
#endif
}

} // namespace

std::string GetConfigPath()
{
    return ConfigPathFor("KernAmp", "kernamp");
}

std::string GetLegacyConfigPath()
{
    return ConfigPathFor("Zamphenom", "zamphenom");
}

bool LoadConfig(Config& cfg)
{
    // KernAmp was called Zamphenom until 2026-12-07: with no KernAmp config yet, start from the old one (its folders
    // -- imported firmware, rigs, DSP segments -- stay where they are). The next SaveConfig writes the KernAmp file;
    // the old file is never changed.
    std::ifstream f(GetConfigPath(), std::ios::binary);
    if (!f) f.open(GetLegacyConfigPath(), std::ios::binary);
    if (!f) return false;

    std::ostringstream ss;
    ss << f.rdbuf();
    const std::string json = ss.str();

    bool found = false;
    std::string v = FindStringField(json, "segDir", found);
    if (found) cfg.segDir = v;
    v = FindStringField(json, "rigStream", found);
    if (found) cfg.rigStream = v;
    v = FindStringField(json, "fwDir", found);
    if (found) cfg.fwDir = v;
    v = FindStringField(json, "model", found);
    if (found && (v == "MK1" || v == "MK2")) cfg.model = v;
    v = FindStringField(json, "uiScale", found);
    if (found && !v.empty()) cfg.uiScale = v;
    v = FindStringField(json, "pedalLinks", found);
    if (found) cfg.pedalLinks = v;
    v = FindStringField(json, "midiChannel", found);
    if (found) { const int n = std::atoi(v.c_str()); if (n >= 0 && n <= 16) cfg.midiChannel = std::to_string(n); }
    for (auto c : {std::make_pair("inputChannel", &cfg.inputChannel), std::make_pair("returnInput", &cfg.returnInput), std::make_pair("sendOutput", &cfg.sendOutput)}) {
        v = FindStringField(json, c.first, found);
        if (const int n = std::atoi(v.c_str()); found && n >= 1 && n <= 16) *c.second = std::to_string(n);
    }
    v = FindStringField(json, "latchPedal", found);
    if (found && (v == "0" || v == "1")) cfg.latchPedal = v;
    v = FindStringField(json, "tapTuner", found);
    if (found) cfg.tapTuner = v;
    v = FindStringField(json, "owner", found);
    if (found) cfg.owner = v;
    v = FindStringField(json, "deviceName", found);
    if (found) cfg.deviceName = v;
    return true;
}

bool SaveConfig(const Config& cfg)
{
    const std::string path = GetConfigPath();
    const size_t sep = path.find_last_of("\\/");
    if (sep != std::string::npos)
        MakeDirsRecursive(path.substr(0, sep));

    const std::string tmp = path + ".part";   // then renamed: a full disk or another instance reading now must not cost the settings
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;

    f << "{\n"
      << "  \"segDir\": \"" << JsonEscape(cfg.segDir) << "\",\n"
      << "  \"rigStream\": \"" << JsonEscape(cfg.rigStream) << "\",\n"
      << "  \"fwDir\": \"" << JsonEscape(cfg.fwDir) << "\",\n"
      << "  \"model\": \"" << JsonEscape(cfg.model) << "\",\n"
      << "  \"uiScale\": \"" << JsonEscape(cfg.uiScale) << "\",\n"
      << "  \"pedalLinks\": \"" << JsonEscape(cfg.pedalLinks) << "\",\n"
      << "  \"midiChannel\": \"" << JsonEscape(cfg.midiChannel) << "\",\n"
      << "  \"inputChannel\": \"" << JsonEscape(cfg.inputChannel) << "\",\n"
      << "  \"returnInput\": \"" << JsonEscape(cfg.returnInput) << "\",\n"
      << "  \"sendOutput\": \"" << JsonEscape(cfg.sendOutput) << "\",\n"
      << "  \"latchPedal\": \"" << JsonEscape(cfg.latchPedal) << "\",\n"
      << "  \"tapTuner\": \"" << JsonEscape(cfg.tapTuner) << "\",\n"
      << "  \"owner\": \"" << JsonEscape(cfg.owner) << "\",\n"
      << "  \"deviceName\": \"" << JsonEscape(cfg.deviceName) << "\"\n"
      << "}\n";
    f.close();
    if (!f) { std::remove(tmp.c_str()); return false; }
#ifdef _WIN32
    std::remove(path.c_str());   // its rename does not replace
#endif
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

} // namespace kernamp
