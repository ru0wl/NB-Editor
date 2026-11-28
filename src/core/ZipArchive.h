#pragma once

// Minimal ZIP reader and writer (stored and deflate entries, no encryption, no
// ZIP64 writing). Plain C++ on top of zlib, so it can be tested without Qt.
//
// Saving a mod works by rewriting the archive: entries that were not edited are
// copied byte for byte (no recompression), edited entries are deflated again.

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace nbeditor {

struct ZipEntry {
    std::string name;
    uint32_t crc = 0;
    uint64_t compressedSize = 0;
    uint64_t size = 0;
    uint64_t localOffset = 0;
    uint16_t method = 0;       // 0 stored, 8 deflate
    uint16_t flags = 0;
    uint16_t modTime = 0;
    uint16_t modDate = 0;
    uint16_t versionMadeBy = 20;
    uint32_t externalAttributes = 0;
    bool directory = false;
};

class ZipArchive {
public:
    bool open(const std::string &path, std::string *error = nullptr);
    const std::string &path() const { return path_; }
    const std::vector<ZipEntry> &entries() const { return entries_; }
    const ZipEntry *find(const std::string &name) const;

    // Decompresses one entry and checks its CRC.
    bool read(const ZipEntry &entry, std::string *out, std::string *error = nullptr) const;
    bool read(const std::string &name, std::string *out, std::string *error = nullptr) const;

    // Writes every file entry below directory. Names that would leave the
    // directory (absolute paths, "..") are skipped. The filter may reject entries.
    bool extractAll(const std::string &directory, std::string *error = nullptr,
                    const std::function<bool(const ZipEntry &)> &filter = {}) const;

    // Rewrites (or creates) the archive: replacements maps entry names to their new
    // content, names that do not exist yet are appended. With backup, the first
    // version of an existing archive is kept as <path>.bak.
    static bool update(const std::string &path, const std::map<std::string, std::string> &replacements,
                       std::string *error = nullptr, bool backup = true);

private:
    std::string path_;
    std::vector<ZipEntry> entries_;
};

// True for names that must not be extracted: absolute, drive letters or ".." parts.
bool zipNameIsUnsafe(const std::string &name);

} // namespace nbeditor
