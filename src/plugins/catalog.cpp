#include "plugins/catalog.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>
#include <thread>

#include <nlohmann/json.hpp>

#if !defined(_WIN32)
#include <csignal>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace phos::plugins {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr int kCatalogVersion = 1;

const char* status_name(ModuleStatus s) {
    switch (s) {
    case ModuleStatus::Ok:
        return "OK";
    case ModuleStatus::Failed:
        return "FAILED";
    case ModuleStatus::Blocked:
        return "BLOCKED";
    }
    return "FAILED";
}

ModuleStatus status_from(const std::string& s) {
    if (s == "OK") {
        return ModuleStatus::Ok;
    }
    return s == "BLOCKED" ? ModuleStatus::Blocked : ModuleStatus::Failed;
}

json class_json(const PluginClass& c) {
    return {{"id", c.id},
            {"name", c.name},
            {"vendor", c.vendor},
            {"version", c.version},
            {"categories", c.categories},
            {"instrument", c.instrument},
            {"loads", c.loads},
            {"error", c.error},
            {"hangs_on_free", c.hangs_on_free}};
}

PluginClass class_from(const json& j) {
    PluginClass c;
    c.id = j.value("id", "");
    c.name = j.value("name", "");
    c.vendor = j.value("vendor", "");
    c.version = j.value("version", "");
    c.categories = j.value("categories", "");
    c.instrument = j.value("instrument", false);
    c.loads = j.value("loads", false);
    c.error = j.value("error", "");
    c.hangs_on_free = j.value("hangs_on_free", false);
    return c;
}

} // namespace

const PluginClass* Catalog::find(const std::string& format, const std::string& id, const CatalogModule** module) const {
    for (const auto& m : modules) {
        if (m.format != format || m.status != ModuleStatus::Ok) {
            continue;
        }
        for (const auto& c : m.classes) {
            if (c.id == id) {
                if (module) {
                    *module = &m;
                }
                return &c;
            }
        }
    }
    return nullptr;
}

bool load_catalog(const fs::path& file, Catalog& out, std::string* error) {
    std::ifstream in(file);
    if (!in) {
        if (error) {
            *error = "no catalog at " + file.string();
        }
        return false;
    }
    const json j = json::parse(in, nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("version", 0) != kCatalogVersion) {
        if (error) {
            *error = "catalog unreadable (scan again)";
        }
        return false;
    }
    Catalog c;
    for (const auto& m : j.value("modules", json::array())) {
        CatalogModule cm;
        cm.format = m.value("format", "");
        cm.path = m.value("path", "");
        cm.stamp = m.value("stamp", std::int64_t{0});
        cm.status = status_from(m.value("status", ""));
        cm.error = m.value("error", "");
        for (const auto& k : m.value("classes", json::array())) {
            cm.classes.push_back(class_from(k));
        }
        c.modules.push_back(std::move(cm));
    }
    out = std::move(c);
    return true;
}

bool save_catalog(const fs::path& file, const Catalog& catalog, std::string* error) {
    json modules = json::array();
    for (const auto& m : catalog.modules) {
        json classes = json::array();
        for (const auto& c : m.classes) {
            classes.push_back(class_json(c));
        }
        modules.push_back({{"format", m.format},
                           {"path", m.path},
                           {"stamp", m.stamp},
                           {"status", status_name(m.status)},
                           {"error", m.error},
                           {"classes", classes}});
    }
    const json j = {{"version", kCatalogVersion}, {"modules", modules}};
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const fs::path tmp = file.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        out << j.dump(2) << '\n';
        if (!out) {
            if (error) {
                *error = "cannot write " + tmp.string();
            }
            return false;
        }
    }
    fs::rename(tmp, file, ec);
    if (ec && error) {
        *error = "cannot write " + file.string() + ": " + ec.message();
    }
    return !ec;
}

std::int64_t module_stamp(const std::string& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        return 0;
    }
    // Nanoseconds or ticks of the file clock (its rep is __int128 on libc++); compared for equality only.
    auto stamp = static_cast<std::int64_t>(fs::last_write_time(path, ec).time_since_epoch().count());
    if (fs::is_directory(path, ec)) { // a bundle: the newest file inside counts
        for (fs::recursive_directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code fe;
            stamp = std::max(stamp,
                             static_cast<std::int64_t>(fs::last_write_time(it->path(), fe).time_since_epoch().count()));
        }
    }
    return stamp;
}

ScanReport scan_modules(Catalog& catalog, const std::string& format, const std::vector<std::string>& paths,
                        const ScanRunner& run, bool retry_blocked,
                        const std::function<void(const std::string&)>& progress) {
    ScanReport report;
    std::map<std::string, CatalogModule> old;
    std::vector<CatalogModule> others;
    for (auto& m : catalog.modules) {
        if (m.format == format) {
            old.emplace(m.path, std::move(m));
        } else {
            others.push_back(std::move(m));
        }
    }
    std::vector<CatalogModule> now;
    for (const auto& path : paths) {
        const auto stamp = module_stamp(path);
        if (auto it = old.find(path); it != old.end() && it->second.stamp == stamp &&
                                      !(retry_blocked && it->second.status == ModuleStatus::Blocked)) {
            now.push_back(std::move(it->second));
            ++report.kept;
            continue;
        }
        if (progress) {
            progress(path);
        }
        CatalogModule m;
        m.format = format;
        m.path = path;
        m.stamp = stamp;
        const ScanResult r = run(format, path);
        ++report.scanned;
        m.error = r.error;
        m.status = r.crashed ? ModuleStatus::Blocked : (r.ok ? ModuleStatus::Ok : ModuleStatus::Failed);
        m.classes = r.classes;
        now.push_back(std::move(m));
    }
    for (const auto& m : now) {
        if (m.status == ModuleStatus::Blocked) {
            ++report.blocked;
        } else if (m.status == ModuleStatus::Failed) {
            ++report.failed;
        } else {
            report.classes += static_cast<int>(
                std::count_if(m.classes.begin(), m.classes.end(), [](const PluginClass& c) { return c.loads; }));
        }
    }
    catalog.modules = std::move(others);
    for (auto& m : now) {
        catalog.modules.push_back(std::move(m));
    }
    return report;
}

std::string scan_result_json(const ScanResult& r) {
    json classes = json::array();
    for (const auto& c : r.classes) {
        classes.push_back(class_json(c));
    }
    return json{{"ok", r.ok}, {"error", r.error}, {"classes", classes}}.dump(2);
}

bool scan_result_from_json(const std::string& text, ScanResult& out) {
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        return false;
    }
    out.ok = j.value("ok", false);
    out.error = j.value("error", "");
    out.classes.clear();
    for (const auto& k : j.value("classes", json::array())) {
        out.classes.push_back(class_from(k));
    }
    return true;
}

int run_child(const std::vector<std::string>& argv, int timeout_ms) {
#if defined(_WIN32)
    (void)argv;
    (void)timeout_ms;
    return -1; // M11: CreateProcess
#else
    if (argv.empty()) {
        return -1;
    }
    std::vector<char*> args;
    for (const auto& a : argv) {
        args.push_back(const_cast<char*>(a.c_str()));
    }
    args.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawn(&pid, args[0], nullptr, nullptr, args.data(), environ) != 0) {
        return -1;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    int status = 0;
    for (;;) {
        const pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            break;
        }
        if (done < 0) {
            return -1;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            return -1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

ScanRunner child_runner(const std::string& exe, const fs::path& tmp_dir, int timeout_ms) {
    return [exe, tmp_dir, timeout_ms](const std::string& format, const std::string& path) {
        ScanResult r;
        std::error_code ec;
        fs::create_directories(tmp_dir, ec);
        const fs::path out = tmp_dir / "scan-result.json";
        fs::remove(out, ec);
        const int code = run_child({exe, "--scan-plugin", path, "--format", format, "--out", out.string()}, timeout_ms);
        std::ifstream in(out);
        std::stringstream text;
        text << in.rdbuf();
        if (code < 0 || !in || !scan_result_from_json(text.str(), r)) {
            r = ScanResult{};
            r.crashed = true;
            r.error = code < 0 ? "crashed or hung while scanning" : "scan wrote no result";
        }
        fs::remove(out, ec);
        return r;
    };
}

} // namespace phos::plugins
