#pragma once
// caramel/filesystem/storage.hpp
// Laravel Storage / Filesystem abstraction — local disk implementation.
//
// API mirrors Laravel's Storage facade:
//   Storage::disk("local").put("path/to/file.txt", "content");
//   Storage::disk("local").get("path/to/file.txt");   // → std::string
//   Storage::disk("local").exists("path/to/file.txt");
//   Storage::disk("local").delete_("path/to/file.txt");
//   Storage::disk("local").files("directory");         // → vector<string>
//   Storage::disk("local").directories("directory");
//   Storage::disk("local").make_directory("dir");
//   Storage::disk("local").delete_directory("dir");
//   Storage::disk("local").copy("src", "dest");
//   Storage::disk("local").move("src", "dest");
//   Storage::disk("local").size("file");               // bytes
//   Storage::disk("local").url("file");                // public URL path
//
// StorageManager holds named disks; Storage is a thin static facade.

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel {
namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// StorageException
// ---------------------------------------------------------------------------
class StorageException : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------------------
// LocalDisk — single-disk local filesystem operations
// ---------------------------------------------------------------------------
class LocalDisk {
public:
    explicit LocalDisk(fs::path root, std::string url_prefix = "/storage")
        : root_(fs::absolute(root)), url_prefix_(std::move(url_prefix)) {
        fs::create_directories(root_);
    }

    // Resolve a relative path safely (prevent path traversal)
    fs::path resolve(const std::string &path) const {
        auto full = fs::weakly_canonical(root_ / path);
        // Guard against traversal outside root
        auto rel = fs::relative(full, root_);
        if (!rel.empty() && rel.native().starts_with(".."))
            throw StorageException("Path traversal not allowed: " + path);
        return full;
    }

    // ---- read / write ----

    bool exists(const std::string &path) const {
        return fs::exists(resolve(path));
    }

    std::string get(const std::string &path) const {
        auto p = resolve(path);
        std::ifstream f(p, std::ios::binary);
        if (!f) throw StorageException("File not found: " + path);
        return {std::istreambuf_iterator<char>(f), {}};
    }

    std::optional<std::string> try_get(const std::string &path) const {
        if (!exists(path)) return std::nullopt;
        return get(path);
    }

    bool put(const std::string &path, const std::string &contents) {
        auto p = resolve(path);
        fs::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << contents;
        return true;
    }

    bool append(const std::string &path, const std::string &contents) {
        auto p = resolve(path);
        fs::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary | std::ios::app);
        if (!f) return false;
        f << contents;
        return true;
    }

    bool prepend(const std::string &path, const std::string &contents) {
        auto existing = try_get(path).value_or("");
        return put(path, contents + existing);
    }

    // ---- metadata ----

    int64_t size(const std::string &path) const {
        return static_cast<int64_t>(fs::file_size(resolve(path)));
    }

    int64_t last_modified(const std::string &path) const {
        auto t = fs::last_write_time(resolve(path));
        // Convert to seconds since epoch (C++20 clock_cast not universally available)
        auto sctp = std::chrono::file_clock::to_sys(t);
        return std::chrono::duration_cast<std::chrono::seconds>(
                   sctp.time_since_epoch()).count();
    }

    std::string mime_type(const std::string &path) const {
        auto ext = fs::path(path).extension().string();
        // Minimal MIME table
        static const std::unordered_map<std::string, std::string> table = {
            {".txt",  "text/plain"},
            {".html", "text/html"},
            {".htm",  "text/html"},
            {".css",  "text/css"},
            {".js",   "application/javascript"},
            {".json", "application/json"},
            {".xml",  "application/xml"},
            {".png",  "image/png"},
            {".jpg",  "image/jpeg"},
            {".jpeg", "image/jpeg"},
            {".gif",  "image/gif"},
            {".svg",  "image/svg+xml"},
            {".pdf",  "application/pdf"},
            {".zip",  "application/zip"},
        };
        auto it = table.find(ext);
        return (it != table.end()) ? it->second : "application/octet-stream";
    }

    // ---- file operations ----

    bool delete_(const std::string &path) {
        std::error_code ec;
        return fs::remove(resolve(path), ec);
    }

    bool copy(const std::string &from, const std::string &to) {
        std::error_code ec;
        auto dst = resolve(to);
        fs::create_directories(dst.parent_path());
        fs::copy_file(resolve(from), dst,
                      fs::copy_options::overwrite_existing, ec);
        return !ec;
    }

    bool move(const std::string &from, const std::string &to) {
        std::error_code ec;
        auto dst = resolve(to);
        fs::create_directories(dst.parent_path());
        fs::rename(resolve(from), dst, ec);
        return !ec;
    }

    // ---- directory operations ----

    bool make_directory(const std::string &path) {
        std::error_code ec;
        fs::create_directories(resolve(path), ec);
        return !ec;
    }

    bool delete_directory(const std::string &path) {
        std::error_code ec;
        fs::remove_all(resolve(path), ec);
        return !ec;
    }

    // files() — non-recursive listing of files in a directory
    std::vector<std::string> files(const std::string &directory = "") const {
        std::vector<std::string> result;
        auto dir = resolve(directory.empty() ? "." : directory);
        if (!fs::is_directory(dir)) return result;
        for (auto const &entry : fs::directory_iterator(dir)) {
            if (entry.is_regular_file())
                result.push_back(fs::relative(entry.path(), root_).string());
        }
        return result;
    }

    // all_files() — recursive listing
    std::vector<std::string> all_files(const std::string &directory = "") const {
        std::vector<std::string> result;
        auto dir = resolve(directory.empty() ? "." : directory);
        if (!fs::is_directory(dir)) return result;
        for (auto const &entry : fs::recursive_directory_iterator(dir)) {
            if (entry.is_regular_file())
                result.push_back(fs::relative(entry.path(), root_).string());
        }
        return result;
    }

    // directories() — subdirectory names in a directory
    std::vector<std::string> directories(const std::string &directory = "") const {
        std::vector<std::string> result;
        auto dir = resolve(directory.empty() ? "." : directory);
        if (!fs::is_directory(dir)) return result;
        for (auto const &entry : fs::directory_iterator(dir)) {
            if (entry.is_directory())
                result.push_back(fs::relative(entry.path(), root_).string());
        }
        return result;
    }

    // ---- URL ----

    std::string url(const std::string &path) const {
        return url_prefix_ + "/" + path;
    }

    const fs::path &root() const { return root_; }

private:
    fs::path    root_;
    std::string url_prefix_;
};

// ---------------------------------------------------------------------------
// StorageManager — registry of named disks
// ---------------------------------------------------------------------------
class StorageManager {
public:
    void add_disk(const std::string &name, fs::path root,
                  const std::string &url_prefix = "/storage") {
        disks_.emplace(name, LocalDisk{std::move(root), url_prefix});
    }

    LocalDisk &disk(const std::string &name = "local") {
        auto it = disks_.find(name);
        if (it == disks_.end())
            throw StorageException("Unknown disk: " + name);
        return it->second;
    }

    bool has_disk(const std::string &name) const {
        return disks_.count(name) > 0;
    }

private:
    std::unordered_map<std::string, LocalDisk> disks_;
};

// ---------------------------------------------------------------------------
// Storage — static singleton facade (optional convenience)
// ---------------------------------------------------------------------------
class Storage {
public:
    static StorageManager &manager() {
        static StorageManager mgr;
        return mgr;
    }

    static LocalDisk &disk(const std::string &name = "local") {
        return manager().disk(name);
    }
};

} // namespace caramel
