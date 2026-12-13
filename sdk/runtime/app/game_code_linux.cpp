// The recompiled game code is built on the player's PC, so a release carries none of it: xbe_recomp translates each
// xbe of GameInfo::images to C++, the player's clang++ compiles that and links it into <exe>.so beside the
// executables. The first start does this behind a window with a progress bar. Finished objects are kept, so a closed
// window or a crash loses only the files in progress and the next start carries on. What game_code.cpp is on Windows.
#include <SDL3/SDL.h>

#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <string_view>
#include <thread>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "core/log.h"
#include "image_symbols.h"
#include "kernel/disc.h"
#include "xbe/xbe.h"

extern const char kImageSha1[];  // the xbe the build recompiled into this executable, written by CMake

namespace dispatch {
bool Load(const std::filesystem::path& dll);  // cpu/dispatch.cpp
}

namespace app {

namespace {

namespace fs = std::filesystem;

// an executable and the xbe recompiled into it, from GameInfo::images, with the config that names that xbe
struct Image {
    std::string exe;
    std::string xbe;
    fs::path config;
};

// as sdk/cmake/XbeRecomp.cmake compiles it
const std::vector<std::string> kClangFlags = {"-std=c++20", "-O2", "-march=x86-64-v2", "-fPIC", "-fno-strict-aliasing",
                                              "-DNDEBUG", "-DX86_GAME_CODE", "-nostdinc", "-nostdinc++", "-w"};
constexpr uint64_t kJobMemory = 512ull << 20;  // a compiler's peak on the biggest file is about half of this
constexpr uint64_t kDiskNeeded = 1ull << 30;    // both images' sources, objects and libraries, with room to spare

enum class Stage { Translating, Compiling, Linking, Ready };

// written by the build thread, read by the window
struct Progress {
    std::atomic<Stage> stage{Stage::Translating};
    std::atomic<uint64_t> bytes_done{0};
    std::atomic<uint64_t> bytes_total{0};
    std::atomic<uint32_t> files_done{0};
    std::atomic<uint32_t> files_total{0};
    std::atomic<uint32_t> first_wave{1};  // files compiled before the time left is worth showing
    std::atomic<int64_t> compile_start{0};  // steady clock ms
    std::atomic<bool> cancel{false};
};

Progress g_progress;
std::string g_failure;  // the step that failed, written by the build thread before it ends

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

fs::path CompilerDir() { return ExeDir() / "compiler"; }

// the compiler: the XBE_CLANG environment variable, else the newest clang++ on the PATH
std::string Clang() {
    static const std::string found = [] {
        if (const char* given = std::getenv("XBE_CLANG"); given && *given) return std::string(given);
        std::vector<std::string> names{"clang++"};
        for (int version = 30; version >= 14; version--) names.push_back("clang++-" + std::to_string(version));
        std::string path = std::getenv("PATH") ? std::getenv("PATH") : "/usr/local/bin:/usr/bin:/bin";
        for (const std::string& name : names) {
            for (size_t at = 0; at <= path.size();) {
                size_t end = std::min(path.find(':', at), path.size());
                std::string full = path.substr(at, end - at) + "/" + name;
                if (access(full.c_str(), X_OK) == 0) return full;
                at = end + 1;
            }
        }
        return std::string();
    }();
    return found;
}

uint32_t EntryOf(const std::vector<uint8_t>& xbe) {
    xbe::Image image;
    std::string error;
    return image.Parse(xbe, error) ? image.entry : 0;
}

// the config in compiler/config whose [xbe] path is this xbe; an included one has no path. Releases of one xbe each
// have a config, told apart by the entry point xbe_symbols wrote into it.
fs::path ConfigFor(const std::string& xbe, const std::vector<uint8_t>& data = {}) {
    uint32_t entry = data.empty() ? 0 : EntryOf(data);
    fs::path first;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(CompilerDir() / "config", ec)) {
        try {
            toml::table t = toml::parse_file(e.path().string());
            std::string path = t["xbe"]["path"].value_or(std::string());
            if (path.substr(path.find_last_of("/\\") + 1) != xbe) continue;
            if (entry && t["xbe"]["entry"].value_or(int64_t(0)) == entry) return e.path();
            if (first.empty()) first = e.path();
        } catch (const toml::parse_error&) {
        }
    }
    return first;
}

std::vector<Image> Images() {
    std::vector<Image> images;
    for (auto& [xbe, exe] : kGame.images) images.push_back({exe, xbe, ConfigFor(xbe)});
    return images;
}

fs::path WorkDir(const Image& image) { return CompilerDir() / "work" / image.exe; }
fs::path CodeLibrary(const Image& image) { return ExeDir() / (image.exe + ".so"); }
// beside the library, so deleting the compiler folder keeps it
fs::path StampFile(const Image& image) { return ExeDir() / (image.exe + "_built.txt"); }
fs::path CompileLog() { return DataDir() / "logs" / "compile.log"; }

// keeps the failed step for the message the player sees; false, to return
bool RecordFailure(const std::string& what) {
    g_failure = what;
    LOGE("Game code: %s", what.c_str());
    return false;
}

// an image to build, with what its finished library is stamped with
struct Target {
    const Image* image = nullptr;
    std::vector<uint8_t> xbe;
    std::string stamp;
};

// a library serves the executable it was built for and the xbe it was translated from
bool StampFor(const Image& image, const std::vector<uint8_t>& xbe, std::string& stamp) {
    struct stat exe {};
    if (stat((ExeDir() / image.exe).c_str(), &exe) != 0) return false;
    stamp = std::to_string(exe.st_size) + " " + std::to_string(exe.st_mtime) + " " + Sha1(xbe);
    return true;
}

// the build's own library has no stamp: it is current when newer than the executable and the game is the release it
// was built from
bool Current(const Target& target) {
    std::error_code ec;
    fs::file_time_type built = fs::last_write_time(CodeLibrary(*target.image), ec);
    if (ec) return false;
    std::ifstream f(StampFile(*target.image));
    bool built_release = target.image->xbe != IMAGE_XBE || Sha1(target.xbe) == kImageSha1;
    if (!f) return built_release && built > fs::last_write_time(ExeDir() / target.image->exe, ec);
    std::string line;
    return std::getline(f, line) && line == target.stamp;
}

// an image's xbe from the game in assets: the extracted file, else the mounted disc image
bool ReadXbe(const GameFiles& game, const char* name, std::vector<uint8_t>& out) {
    if (std::string_view(name) == IMAGE_XBE) {
        out = game.xbe;
        return true;
    }
    std::ifstream f(game.dir / name, std::ios::binary);
    if (f) {
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    }
    const kernel::Disc* disc = kernel::MountedDisc();
    return disc && disc->Load(name, out);
}

std::vector<Target> StaleTargets(const GameFiles& game, std::vector<Image>& images) {
    std::vector<Target> stale;
    for (Image& image : images) {
        Target target{&image};
        if (!ReadXbe(game, image.xbe.c_str(), target.xbe)) {
            LOGR("Game code: no %s in the game files, %s is not built", image.xbe.c_str(), image.exe.c_str());
            continue;
        }
        image.config = ConfigFor(image.xbe, target.xbe);
        if (!StampFor(image, target.xbe, target.stamp) || Current(target)) continue;
        stale.push_back(std::move(target));
    }
    return stale;
}

// a source to compile and the object it makes
struct Job {
    fs::path source;
    fs::path object;
    uint64_t bytes = 0;
};

uint32_t PartitionCount(const Image& image) {
    try {
        toml::table t = toml::parse_file(image.config.string());
        return uint32_t(t["xbe"]["partitions"].value_or(int64_t(0)));
    } catch (const toml::parse_error&) {
        return 0;
    }
}

// the newest of what every object of an image is built from besides its own source
fs::file_time_type SharedInputsTime(const Image& image) {
    std::error_code ec;
    fs::file_time_type newest = fs::last_write_time(WorkDir(image) / "x86_recomp_shared.h", ec);
    for (auto& e : fs::recursive_directory_iterator(CompilerDir() / "include", ec))
        newest = std::max(newest, e.last_write_time(ec));
    return newest;
}

// the image's sources whose object is missing or older than what it is built from
void AddJobs(const Image& image, std::vector<Job>& jobs) {
    fs::path work = WorkDir(image);
    std::vector<std::string> names{"x86_func_mapping"};
    for (uint32_t i = 0; i < PartitionCount(image); i++) names.push_back("x86_recomp." + std::to_string(i));
    fs::file_time_type shared = SharedInputsTime(image);
    for (const std::string& name : names) {
        Job job{work / (name + ".cpp"), work / (name + ".o")};
        std::error_code ec;
        job.bytes = fs::file_size(job.source, ec);
        fs::file_time_type built = fs::last_write_time(job.object, ec);
        if (!ec && built > shared && built > fs::last_write_time(job.source, ec)) continue;
        jobs.push_back(std::move(job));
    }
}

// compilers that run at once: one a logical processor, as many as the free memory holds
size_t Slots() {
    struct sysinfo memory {};
    sysinfo(&memory);
    uint64_t available = uint64_t(memory.freeram + memory.bufferram) * memory.mem_unit;
    if (std::ifstream f("/proc/meminfo"); f) {
        for (std::string key; f >> key;) {
            uint64_t kb = 0;
            if (key == "MemAvailable:" && f >> kb) available = kb * 1024;
            f.ignore(256, '\n');
        }
    }
    size_t by_cpu = std::max(1u, std::thread::hardware_concurrency());
    return std::clamp<size_t>(std::min(size_t(available / kJobMemory), by_cpu), 1, 64);
}

// starts and waits on the build's processes, which are ended when the build is cancelled; their output goes to
// logs/compile.log
class Processes {
public:
    Processes() { log_ = open(CompileLog().c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644); }
    ~Processes() {
        Cancel();
        if (log_ >= 0) close(log_);
    }

    // 0 when it did not start
    pid_t Start(const std::vector<std::string>& command, const fs::path& dir) {
        std::vector<char*> argv;
        for (const std::string& part : command) argv.push_back(const_cast<char*>(part.c_str()));
        argv.push_back(nullptr);
        pid_t child = fork();
        if (child < 0) {
            LOGE("game code: could not start %s", command[0].c_str());
            return 0;
        }
        if (child == 0) {
            if (log_ >= 0) {
                dup2(log_, STDOUT_FILENO);
                dup2(log_, STDERR_FILENO);
            }
            if (chdir(dir.c_str()) != 0) _exit(126);
            setpgid(0, 0);
            nice(5);
            execvp(argv[0], argv.data());
            _exit(127);  // as a shell says a command was not found
        }
        running_.push_back(child);
        return child;
    }

    // one of the running processes that has ended, with its exit code in code; 0 after 250 ms without one
    pid_t WaitAny(int& code) {
        for (int tries = 0; tries < 25; tries++) {
            for (pid_t pid : running_) {
                int status = 0;
                if (waitpid(pid, &status, WNOHANG) != pid) continue;
                running_.erase(std::find(running_.begin(), running_.end(), pid));
                code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
                return pid;
            }
            usleep(10000);
        }
        return 0;
    }

    // every one's exit code by pid, in the order they end; false when cancelled, which ends every process of the build
    bool WaitAll(std::vector<std::pair<pid_t, int>>& codes) {
        while (!running_.empty()) {
            int code = 0;
            if (pid_t pid = WaitAny(code)) codes.emplace_back(pid, code);
            if (g_progress.cancel) return Cancel();
        }
        return true;
    }

    bool Cancel() {
        for (pid_t pid : running_) {
            kill(pid, SIGKILL);
            waitpid(pid, nullptr, 0);
        }
        running_.clear();
        return false;
    }

private:
    int log_ = -1;
    std::vector<pid_t> running_;
};

// xbe_recomp writes each image's C++ into its work folder, the images side by side
bool Translate(std::vector<Target>& targets, Processes& run) {
    std::vector<pid_t> started;
    for (Target& target : targets) {
        fs::path work = WorkDir(*target.image);
        fs::path xbe = work / target.image->xbe;
        std::ofstream(xbe, std::ios::binary).write(reinterpret_cast<const char*>(target.xbe.data()), std::streamsize(target.xbe.size()));
        pid_t pid = run.Start({(CompilerDir() / "xbe_recomp").string(), target.image->config.string(), xbe.string(),
                               work.string(), "--xdk", (CompilerDir() / "xdk").string()}, work);
        if (!pid) return RecordFailure("xbe_recomp could not be started.");
        started.push_back(pid);
    }
    std::vector<std::pair<pid_t, int>> codes;
    if (!run.WaitAll(codes)) return false;
    bool ok = true;
    for (auto& [pid, code] : codes) {
        size_t i = size_t(std::find(started.begin(), started.end(), pid) - started.begin());
        if (code) ok = RecordFailure("Translating " + targets[i].image->xbe + " failed.");
    }
    return ok;
}

std::vector<std::string> CompileCommand(const Job& job) {
    fs::path include = CompilerDir() / "include";
    std::vector<std::string> command{Clang()};
    command.insert(command.end(), kClangFlags.begin(), kClangFlags.end());
    for (const std::string& part : {std::string("-isystem"), (include / "freestanding").string(), "-I" + include.string(),
                                    std::string("-c"), job.source.filename().string(), std::string("-o"),
                                    job.object.filename().string() + ".tmp"})
        command.push_back(part);
    return command;
}

// an object is written beside its final name and moved there once whole
bool FinishJob(const Job& job, int code) {
    std::string name = job.source.parent_path().filename().string() + "/" + job.source.filename().string();
    if (code) return RecordFailure("Compiling " + name + " failed.");
    fs::path temp = job.object;
    temp += ".tmp";
    std::error_code ec;
    fs::rename(temp, job.object, ec);
    if (ec) return RecordFailure("Saving the compiled " + name + " failed.");
    g_progress.bytes_done += job.bytes;
    g_progress.files_done++;
    return true;
}

// the biggest files first, as many at once as Slots allows
bool Compile(std::vector<Job>& jobs, Processes& run) {
    std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) { return a.bytes > b.bytes; });
    size_t slots = Slots();
    LOGR("Game code: compiling %zu files, %zu at a time, with %s", jobs.size(), slots, Clang().c_str());
    for (const Job& job : jobs) g_progress.bytes_total += job.bytes;
    g_progress.files_total = uint32_t(jobs.size());
    g_progress.first_wave = uint32_t(std::min(slots, jobs.size()));
    g_progress.compile_start = NowMs();
    g_progress.stage = Stage::Compiling;

    std::vector<std::pair<pid_t, const Job*>> running;
    size_t next = 0;
    while (next < jobs.size() || !running.empty()) {
        for (; running.size() < slots && next < jobs.size(); next++) {
            pid_t pid = run.Start(CompileCommand(jobs[next]), jobs[next].source.parent_path());
            if (!pid) {
                RecordFailure("clang++ could not be started.");
                return run.Cancel();
            }
            running.emplace_back(pid, &jobs[next]);
        }
        int code = 0;
        pid_t done = run.WaitAny(code);
        if (g_progress.cancel) return run.Cancel();
        if (!done) continue;
        auto it = std::find_if(running.begin(), running.end(), [&](auto& r) { return r.first == done; });
        if (it == running.end()) continue;
        if (!FinishJob(*it->second, code)) return run.Cancel();
        running.erase(it);
    }
    return true;
}

// the objects into the library: its undefined names are the executable's, bound when the executable opens it; then
// the stamp says what it was built from
bool Link(const Target& target, Processes& run) {
    const Image& image = *target.image;
    fs::path library = CodeLibrary(image), fresh = library;
    fresh += ".tmp";
    std::vector<std::string> command{Clang(), "-shared", "-nostdlib", "-o", fresh.string(), "x86_func_mapping.o"};
    for (uint32_t i = 0; i < PartitionCount(image); i++) command.push_back("x86_recomp." + std::to_string(i) + ".o");
    if (!run.Start(command, WorkDir(image))) return RecordFailure("clang++ could not be started.");
    std::vector<std::pair<pid_t, int>> codes;
    if (!run.WaitAll(codes)) return false;
    std::error_code ec;
    if (!codes.empty() && !codes[0].second) fs::rename(fresh, library, ec);
    if (codes.empty() || codes[0].second || ec) return RecordFailure("Linking " + library.filename().string() + " failed.");
    std::ofstream(StampFile(image)) << target.stamp << "\n";
    return true;
}

bool Build(std::vector<Target>& targets) {
    Processes run;
    if (!Translate(targets, run)) return false;
    std::vector<Job> jobs;
    for (const Target& target : targets) AddJobs(*target.image, jobs);
    if (!Compile(jobs, run)) return false;
    g_progress.stage = Stage::Linking;
    for (const Target& target : targets)
        if (!Link(target, run)) return false;
    return true;
}

// what stops a build before it starts, for the player to fix; empty when nothing does
std::string Blocker(const std::vector<Target>& targets) {
    const char* missing = "The compiler folder is missing files. Extract the whole release again, then start the game.";
    std::error_code ec;
    if (!fs::exists(CompilerDir() / "xbe_recomp", ec)) return missing;
    if (Clang().empty())
        return "Preparing the game needs the Clang compiler, which was not found. Install it (the package is named "
               "clang on most systems), then start the game again.";
    for (const Target& target : targets) {
        if (target.image->config.empty()) return missing;
        fs::create_directories(WorkDir(*target.image), ec);
        if (ec) return "The game's folder cannot be written to. Move it somewhere you can write to, such as your home folder.";
    }
    struct statvfs disk {};
    if (statvfs(CompilerDir().c_str(), &disk) == 0 && uint64_t(disk.f_bavail) * disk.f_frsize < kDiskNeeded)
        return "Preparing the game needs 1 GB of free space on the drive it is on.";
    return {};
}

std::string StageText() {
    switch (g_progress.stage.load()) {
        case Stage::Translating:
            return "Translating the game's code";
        case Stage::Compiling:
            return "Compiling the game's code, file " +
                   std::to_string(std::min(g_progress.files_done + 1, g_progress.files_total.load())) + " of " +
                   std::to_string(g_progress.files_total);
        case Stage::Linking:
            return "Linking the game's code";
        default:
            return "Ready";
    }
}

// from the rate the files compiled so far went at, once every compiler has finished one
std::string TimeLeftText() {
    if (g_progress.stage != Stage::Compiling) return {};
    uint64_t done = g_progress.bytes_done;
    if (g_progress.files_done < g_progress.first_wave || !done) return "working out the time left";
    double elapsed = double(NowMs() - g_progress.compile_start);
    double left = elapsed * double(g_progress.bytes_total - done) / double(done);
    int minutes = int(left / 60000.0 + 0.5);
    if (minutes < 1) return "less than a minute left";
    return "about " + std::to_string(minutes) + (minutes == 1 ? " minute left" : " minutes left");
}

float Fraction() {
    switch (g_progress.stage.load()) {
        case Stage::Translating:
            return 0.0f;
        case Stage::Compiling:
            return g_progress.bytes_total ? float(g_progress.bytes_done) / float(g_progress.bytes_total) : 0.0f;
        default:
            return 1.0f;
    }
}

// the last lines of logs/compile.log, where a compiler's error is
std::string CompileLogTail() {
    constexpr size_t kTailBytes = 1500;
    std::ifstream f(CompileLog(), std::ios::binary | std::ios::ate);
    if (!f) return {};
    std::streamoff size = f.tellg();
    std::streamoff start = size > std::streamoff(kTailBytes) ? size - std::streamoff(kTailBytes) : 0;
    std::string tail(size_t(size - start), '\0');
    f.seekg(start);
    f.read(tail.data(), std::streamsize(tail.size()));
    if (start) tail.erase(0, tail.find('\n') + 1);  // from a whole line
    return tail;
}

std::wstring Wide(const std::string& text) { return fs::path(text).wstring(); }

// The window: the stage and the time left in its title, the progress as a bar. SDL draws no text without a font, so
// the words are in the title bar and on the terminal.
void ShowProgress(SDL_Window* window) {
    std::string title = Utf8(kGame.title) + " - " + StageText();
    if (std::string left = TimeLeftText(); !left.empty()) title += ", " + left;
    static std::string shown;
    if (title != shown) {
        SDL_SetWindowTitle(window, title.c_str());
        std::fprintf(stderr, "%s\n", title.c_str());
        shown = title;
    }
    SDL_Surface* surface = SDL_GetWindowSurface(window);
    if (!surface) return;
    const SDL_PixelFormatDetails* format = SDL_GetPixelFormatDetails(surface->format);
    auto colour = [&](uint8_t r, uint8_t g, uint8_t b) { return SDL_MapRGB(format, nullptr, r, g, b); };
    SDL_FillSurfaceRect(surface, nullptr, colour(10, 11, 10));
    int margin = surface->h / 3;
    SDL_Rect bar{margin, margin, surface->w - margin * 2, surface->h - margin * 2};
    SDL_FillSurfaceRect(surface, &bar, colour(28, 33, 26));
    bar.w = int(float(bar.w) * Fraction());
    SDL_FillSurfaceRect(surface, &bar, colour(145, 158, 130));
    SDL_UpdateWindowSurface(window);
}

void ShowFailure() {
    std::string text = "Preparing the game failed. " + g_failure;
    if (std::string tail = CompileLogTail(); !tail.empty()) text += "\n\nThe last lines of the log:\n\n" + tail;
    text += "\n\nThe full details are in logs/compile.log.";
    MessageBox(Wide(text));
}

// the build on its own thread, the window on this one; false when it failed or the player closed the window
bool BuildWithWindow(std::vector<Target>& targets) {
    if (std::string blocker = Blocker(targets); !blocker.empty()) {
        MessageBox(Wide(blocker));
        return false;
    }
    SDL_Window* window = nullptr;
    if (SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SDL_DisableScreenSaver();  // no sleep while it works
        window = SDL_CreateWindow(Utf8(kGame.title).c_str(), 640, 96, 0);
    }
    std::atomic<bool> finished{false};
    bool ok = false;
    std::thread worker([&] {
        ok = Build(targets);
        finished = true;
    });
    while (!finished) {
        SDL_Event e;
        while (window && SDL_PollEvent(&e))
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) g_progress.cancel = true;
        if (window) ShowProgress(window);
        else std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    worker.join();
    if (window) {
        SDL_DestroyWindow(window);
        SDL_EnableScreenSaver();
    }
    if (!ok && !g_progress.cancel) ShowFailure();
    return ok;
}

// --prepare: the same build with no window, its progress as lines a launcher reads; never asks anything
bool BuildWithLines(std::vector<Target>& targets) {
    if (std::string blocker = Blocker(targets); !blocker.empty()) {
        PrepareLine(blocker);
        return false;
    }
    std::atomic<bool> finished{false};
    bool ok = false;
    std::thread worker([&] {
        ok = Build(targets);
        finished = true;
    });
    std::string last;
    for (int tick = 0; !finished; tick++) {
        char number[16];
        // the compile is nearly all of the work; translating comes before it and linking after
        float at = g_progress.stage == Stage::Translating ? 0.02f : 0.05f + 0.9f * Fraction();
        snprintf(number, sizeof number, "%.2f", g_progress.stage == Stage::Linking ? 0.97f : at);
        std::string line = std::string("progress ") + number + " " + StageText();
        if (line != last || tick % 60 == 59) PrepareLine(last = line);  // and once a minute, so it is seen alive
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    worker.join();
    if (ok) {
        PrepareLine("progress 1 Ready");
        return true;
    }
    if (std::string tail = CompileLogTail(); !tail.empty()) PrepareLine(tail);
    PrepareLine("Preparing the game failed. " + g_failure + " The full details are in logs/compile.log.");
    return false;
}

}  // namespace

bool PrepareGameCode(const GameFiles& game) {
    // one build at a time: a second copy of the game started meanwhile waits for it, then finds the library current
    int lock = open((ExeDir() / ".game_code.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (lock >= 0) flock(lock, LOCK_EX);
    std::vector<Image> images = Images();
    std::vector<Target> stale = StaleTargets(game, images);
    for (const Target& target : stale) LOGR("Game code: building %s.so", target.image->exe.c_str());
    bool built = stale.empty() || (PrepareOnly() ? BuildWithLines(stale) : BuildWithWindow(stale));
    if (lock >= 0) close(lock);
    if (!built) return false;
    if (PrepareOnly()) {
        if (stale.empty()) PrepareLine("progress 1 Already built");
        return true;
    }
    for (const Image& image : images)
        if (image.xbe == IMAGE_XBE && dispatch::Load(CodeLibrary(image))) return true;
    MessageBox(L"The game's code could not be loaded, see the log in the logs folder.");
    return false;
}

}  // namespace app
