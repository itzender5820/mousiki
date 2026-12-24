#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace mousiki_test {

namespace fs = std::filesystem;

struct TestResult {
    std::string name;
    bool passed = true;
    std::vector<std::string> failures;
};

class Suite {
public:
    explicit Suite(std::string subsystem) : subsystem_(std::move(subsystem)) {}

    void run(const std::string& name, const std::function<void(TestResult&)>& fn) {
        TestResult r{name, true, {}};
        try {
            fn(r);
        } catch (const std::exception& e) {
            r.passed = false;
            r.failures.push_back(std::string("uncaught std::exception: ") + e.what());
        } catch (...) {
            r.passed = false;
            r.failures.push_back("uncaught non-standard exception");
        }
        if (r.passed && r.failures.empty()) {
            ++passed_;
            std::cout << "[PASS] " << subsystem_ << "::" << r.name << "\n";
        } else {
            r.passed = false;
            ++failed_;
            std::cout << "[FAIL] " << subsystem_ << "::" << r.name << "\n";
            for (const auto& msg : r.failures) {
                std::cout << "       -> " << msg << "\n";
            }
        }
    }

    int summary() const {
        std::cout << "=== SUMMARY [" << subsystem_ << "]: total=" << (passed_ + failed_)
                  << " passed=" << passed_ << " failed=" << failed_ << " ===\n";
        return failed_ == 0 ? 0 : 1;
    }

private:
    std::string subsystem_;
    int passed_ = 0;
    int failed_ = 0;
};

inline void expect(TestResult& r, bool cond, const std::string& msg) {
    if (!cond) {
        r.passed = false;
        r.failures.push_back(msg);
    }
}

class TempDir {
public:
    explicit TempDir(const char* prefix = "mousiki_test_") {
        const char* base = std::getenv("TMPDIR");
        std::string root = (base && *base) ? std::string(base) : "/tmp";
        if (root.back() != '/') root += '/';
        std::string tmpl = root + prefix + "XXXXXX";
        std::vector<char> buf(tmpl.begin(), tmpl.end());
        buf.push_back('\0');
        char* created = mkdtemp(buf.data());
        if (!created) {
            throw std::runtime_error("mkdtemp failed");
        }
        path_ = created;
    }

    ~TempDir() {
        restore_perms(path_);
        std::error_code ec;
        fs::remove_all(path_, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const fs::path& path() const { return path_; }

    static void restore_perms(const fs::path& root) {
        std::error_code ec;
        chmod(root.c_str(), 0700);
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
        fs::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            std::error_code sec;
            auto st = it->symlink_status(sec);
            if (!sec && st.type() == fs::file_type::directory) {
                chmod(it->path().c_str(), 0700);
            } else if (!sec && st.type() == fs::file_type::regular) {
                chmod(it->path().c_str(), 0600);
            }
        }
    }

private:
    fs::path path_;
};

class EnvGuard {
public:
    EnvGuard(const char* name, const std::string& val) : name_(name) {
        const char* old = std::getenv(name);
        if (old) {
            had_old_ = true;
            old_val_ = old;
        }
        setenv(name, val.c_str(), 1);
    }
    ~EnvGuard() {
        if (had_old_) setenv(name_.c_str(), old_val_.c_str(), 1);
        else unsetenv(name_.c_str());
    }
    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;

private:
    std::string name_;
    bool had_old_ = false;
    std::string old_val_;
};

class EnvUnsetGuard {
public:
    explicit EnvUnsetGuard(const char* name) : name_(name) {
        const char* old = std::getenv(name);
        if (old) {
            had_old_ = true;
            old_val_ = old;
        }
        unsetenv(name);
    }
    ~EnvUnsetGuard() {
        if (had_old_) setenv(name_.c_str(), old_val_.c_str(), 1);
        else unsetenv(name_.c_str());
    }
    EnvUnsetGuard(const EnvUnsetGuard&) = delete;
    EnvUnsetGuard& operator=(const EnvUnsetGuard&) = delete;

private:
    std::string name_;
    bool had_old_ = false;
    std::string old_val_;
};

inline void write_file(const fs::path& p, const std::string& content) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

inline std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

} // namespace mousiki_test
