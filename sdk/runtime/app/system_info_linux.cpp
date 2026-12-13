// the log's opening lines on Linux: what the game runs on and with which settings
#include <sys/sysinfo.h>
#include <sys/utsname.h>

#include <cstring>
#include <ctime>
#include <fstream>
#include <string>
#include <thread>

#include "app/app.h"
#include "core/log.h"
#include "image_symbols.h"

namespace app {

namespace {

// the value of a "key<separator>value" line in a file, quotes dropped
std::string Field(const char* file, const std::string& key, char separator) {
    std::ifstream f(file);
    for (std::string line; std::getline(f, line);) {
        size_t at = line.find(separator);
        if (at == std::string::npos) continue;
        std::string name = line.substr(0, at);
        name.erase(name.find_last_not_of(" \t") + 1);
        if (name != key) continue;
        std::string value = line.substr(at + 1);
        value.erase(0, value.find_first_not_of(" \t\""));
        value.erase(value.find_last_not_of(" \t\"") + 1);
        return value;
    }
    return {};
}

}  // namespace

void LogSystem() {
    std::time_t now = std::time(nullptr);
    char date[32] = {};
    std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    LOGR("%s (%s), %s", Utf8(kGame.title).c_str(), IMAGE_XBE, date);
    LOGR("Path: %s", ExeDir().c_str());
    std::string os = Field("/etc/os-release", "PRETTY_NAME", '=');
    utsname kernel{};
    uname(&kernel);
    LOGR("OS: %s (Linux %s)", os.empty() ? "unknown" : os.c_str(), kernel.release);
    std::string cpu = Field("/proc/cpuinfo", "model name", ':');
    LOGR("CPU: %s (%u threads)", cpu.empty() ? "unknown" : cpu.c_str(), std::thread::hardware_concurrency());
    struct sysinfo memory {};
    sysinfo(&memory);
    LOGR("RAM: %.1f GB", double(memory.totalram) * memory.mem_unit / 1073741824.0);
    LogSettings();
}

}  // namespace app
