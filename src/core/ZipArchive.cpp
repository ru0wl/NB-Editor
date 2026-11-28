#include "ZipArchive.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <set>

namespace nbeditor {
namespace {

constexpr uint32_t kLocalSignature = 0x04034b50;
constexpr uint32_t kCentralSignature = 0x02014b50;
constexpr uint32_t kEndSignature = 0x06054b50;
constexpr uint16_t kFlagEncrypted = 0x0001;
constexpr uint16_t kFlagDataDescriptor = 0x0008;

void setError(std::string *error, const std::string &message)
{
    if (error) *error = message;
}

uint16_t u16(const unsigned char *p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t u32(const unsigned char *p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16)
        | (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t u64(const unsigned char *p) { return static_cast<uint64_t>(u32(p)) | (static_cast<uint64_t>(u32(p + 4)) << 32); }

void put16(std::string &out, uint16_t v)
{
    out.push_back(static_cast<char>(v & 0xFF));
    out.push_back(static_cast<char>((v >> 8) & 0xFF));
}
void put32(std::string &out, uint32_t v)
{
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

bool readFile(std::ifstream &file, uint64_t offset, void *buffer, size_t size)
{
    file.clear();
    file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    file.read(static_cast<char *>(buffer), static_cast<std::streamsize>(size));
    return static_cast<size_t>(file.gcount()) == size;
}

bool inflateRaw(const std::string &input, uint64_t expectedSize, std::string *out)
{
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) return false;
    out->clear();
    out->reserve(static_cast<size_t>(expectedSize));
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data()));
    stream.avail_in = static_cast<uInt>(input.size());
    std::string chunk(1 << 16, '\0');
    int result = Z_OK;
    while (result != Z_STREAM_END) {
        stream.next_out = reinterpret_cast<Bytef *>(chunk.data());
        stream.avail_out = static_cast<uInt>(chunk.size());
        result = inflate(&stream, Z_NO_FLUSH);
        if (result != Z_OK && result != Z_STREAM_END) {
            inflateEnd(&stream);
            return false;
        }
        out->append(chunk.data(), chunk.size() - stream.avail_out);
        if (result == Z_OK && stream.avail_in == 0 && stream.avail_out != 0) break; // truncated input
    }
    inflateEnd(&stream);
    return result == Z_STREAM_END;
}

bool deflateRaw(const std::string &input, std::string *out)
{
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (deflateInit2(&stream, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
    out->clear();
    out->resize(deflateBound(&stream, static_cast<uLong>(input.size())) + 16);
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data()));
    stream.avail_in = static_cast<uInt>(input.size());
    stream.next_out = reinterpret_cast<Bytef *>(out->data());
    stream.avail_out = static_cast<uInt>(out->size());
    const int result = deflate(&stream, Z_FINISH);
    if (result != Z_STREAM_END) {
        deflateEnd(&stream);
        return false;
    }
    out->resize(stream.total_out);
    deflateEnd(&stream);
    return true;
}

void dosTimeNow(uint16_t *time, uint16_t *date)
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    const int year = std::max(1980, local.tm_year + 1900);
    *time = static_cast<uint16_t>((local.tm_hour << 11) | (local.tm_min << 5) | (local.tm_sec / 2));
    *date = static_cast<uint16_t>(((year - 1980) << 9) | ((local.tm_mon + 1) << 5) | local.tm_mday);
}

uint32_t crcOf(const std::string &data)
{
    return static_cast<uint32_t>(crc32(0L, reinterpret_cast<const Bytef *>(data.data()), static_cast<uInt>(data.size())));
}

} // namespace

bool zipNameIsUnsafe(const std::string &name)
{
    if (name.empty() || name.front() == '/' || name.front() == '\\') return true;
    if (name.size() > 1 && name[1] == ':') return true;
    size_t start = 0;
    while (start <= name.size()) {
        size_t end = name.find_first_of("/\\", start);
        if (end == std::string::npos) end = name.size();
        if (name.substr(start, end - start) == "..") return true;
        start = end + 1;
    }
    return false;
}

const ZipEntry *ZipArchive::find(const std::string &name) const
{
    for (const ZipEntry &entry : entries_) {
        if (entry.name == name) return &entry;
    }
    return nullptr;
}

bool ZipArchive::open(const std::string &path, std::string *error)
{
    entries_.clear();
    path_ = path;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        setError(error, "Cannot open the archive");
        return false;
    }
    file.seekg(0, std::ios::end);
    const uint64_t fileSize = static_cast<uint64_t>(file.tellg());
    if (fileSize < 22) {
        setError(error, "The file is too small to be a zip archive");
        return false;
    }
    const uint64_t tailSize = std::min<uint64_t>(fileSize, 65557);
    std::string tail(static_cast<size_t>(tailSize), '\0');
    if (!readFile(file, fileSize - tailSize, tail.data(), tail.size())) {
        setError(error, "Cannot read the end of the archive");
        return false;
    }
    int64_t endPosition = -1;
    for (int64_t i = static_cast<int64_t>(tail.size()) - 22; i >= 0; --i) {
        if (u32(reinterpret_cast<const unsigned char *>(tail.data()) + i) == kEndSignature) {
            endPosition = i;
            break;
        }
    }
    if (endPosition < 0) {
        setError(error, "This is not a zip archive (no end record)");
        return false;
    }
    const unsigned char *end = reinterpret_cast<const unsigned char *>(tail.data()) + endPosition;
    const uint16_t entryCount = u16(end + 10);
    const uint32_t directorySize = u32(end + 12);
    const uint32_t directoryOffset = u32(end + 16);
    if (entryCount == 0xFFFF || directorySize == 0xFFFFFFFFu || directoryOffset == 0xFFFFFFFFu) {
        setError(error, "ZIP64 archives are not supported");
        return false;
    }
    if (static_cast<uint64_t>(directoryOffset) + directorySize > fileSize) {
        setError(error, "The central directory points outside of the file");
        return false;
    }
    std::string directory(directorySize, '\0');
    if (!readFile(file, directoryOffset, directory.data(), directory.size())) {
        setError(error, "Cannot read the central directory");
        return false;
    }
    const unsigned char *p = reinterpret_cast<const unsigned char *>(directory.data());
    size_t offset = 0;
    for (uint16_t i = 0; i < entryCount; ++i) {
        if (offset + 46 > directory.size() || u32(p + offset) != kCentralSignature) {
            setError(error, "The central directory is damaged");
            return false;
        }
        const unsigned char *h = p + offset;
        ZipEntry entry;
        entry.versionMadeBy = u16(h + 4);
        entry.flags = u16(h + 8);
        entry.method = u16(h + 10);
        entry.modTime = u16(h + 12);
        entry.modDate = u16(h + 14);
        entry.crc = u32(h + 16);
        entry.compressedSize = u32(h + 20);
        entry.size = u32(h + 24);
        const uint16_t nameLength = u16(h + 28);
        const uint16_t extraLength = u16(h + 30);
        const uint16_t commentLength = u16(h + 32);
        entry.externalAttributes = u32(h + 38);
        entry.localOffset = u32(h + 42);
        if (offset + 46 + nameLength + extraLength + commentLength > directory.size()) {
            setError(error, "The central directory is damaged");
            return false;
        }
        entry.name.assign(reinterpret_cast<const char *>(h + 46), nameLength);
        const unsigned char *extra = h + 46 + nameLength;
        size_t extraOffset = 0;
        while (extraOffset + 4 <= extraLength) {
            const uint16_t id = u16(extra + extraOffset);
            const uint16_t length = u16(extra + extraOffset + 2);
            if (id == 0x0001) {
                const unsigned char *data = extra + extraOffset + 4;
                size_t used = 0;
                if (entry.size == 0xFFFFFFFFu && used + 8 <= length) { entry.size = u64(data + used); used += 8; }
                if (entry.compressedSize == 0xFFFFFFFFu && used + 8 <= length) { entry.compressedSize = u64(data + used); used += 8; }
                if (entry.localOffset == 0xFFFFFFFFu && used + 8 <= length) { entry.localOffset = u64(data + used); used += 8; }
            }
            extraOffset += 4 + length;
        }
        entry.directory = !entry.name.empty() && entry.name.back() == '/';
        entries_.push_back(std::move(entry));
        offset += 46 + nameLength + extraLength + commentLength;
    }
    return true;
}

bool ZipArchive::read(const ZipEntry &entry, std::string *out, std::string *error) const
{
    if (entry.flags & kFlagEncrypted) {
        setError(error, "Encrypted entries are not supported: " + entry.name);
        return false;
    }
    std::ifstream file(path_, std::ios::binary);
    if (!file) {
        setError(error, "Cannot open the archive");
        return false;
    }
    unsigned char header[30];
    if (!readFile(file, entry.localOffset, header, sizeof(header)) || u32(header) != kLocalSignature) {
        setError(error, "Damaged local header of " + entry.name);
        return false;
    }
    const uint64_t dataOffset = entry.localOffset + 30 + u16(header + 26) + u16(header + 28);
    std::string raw(static_cast<size_t>(entry.compressedSize), '\0');
    if (!raw.empty() && !readFile(file, dataOffset, raw.data(), raw.size())) {
        setError(error, "Truncated data of " + entry.name);
        return false;
    }
    if (entry.method == 0) {
        *out = std::move(raw);
    } else if (entry.method == 8) {
        if (!inflateRaw(raw, entry.size, out)) {
            setError(error, "Cannot decompress " + entry.name);
            return false;
        }
    } else {
        setError(error, "Unsupported compression method in " + entry.name);
        return false;
    }
    if (out->size() != entry.size || crcOf(*out) != entry.crc) {
        setError(error, "Checksum mismatch in " + entry.name);
        return false;
    }
    return true;
}

bool ZipArchive::read(const std::string &name, std::string *out, std::string *error) const
{
    const ZipEntry *entry = find(name);
    if (!entry) {
        setError(error, "No such entry: " + name);
        return false;
    }
    return read(*entry, out, error);
}

bool ZipArchive::extractAll(const std::string &directory, std::string *error,
                            const std::function<bool(const ZipEntry &)> &filter) const
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(directory, ec);
    for (const ZipEntry &entry : entries_) {
        if (entry.directory || zipNameIsUnsafe(entry.name)) continue;
        if (filter && !filter(entry)) continue;
        const fs::path target = fs::path(directory) / fs::path(entry.name);
        fs::create_directories(target.parent_path(), ec);
        std::string data;
        std::string message;
        if (!read(entry, &data, &message)) {
            setError(error, message);
            return false;
        }
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        if (!out) {
            setError(error, "Cannot write " + target.string());
            return false;
        }
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    return true;
}

bool ZipArchive::update(const std::string &path, const std::map<std::string, std::string> &replacements,
                        std::string *error, bool backup)
{
    namespace fs = std::filesystem;
    ZipArchive source;
    const bool exists = fs::exists(path);
    if (exists && !source.open(path, error)) return false;

    struct Record {
        ZipEntry entry;
        uint64_t newOffset = 0;
    };
    std::vector<Record> records;
    const std::string temporary = path + ".nbwrite";
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out) {
        setError(error, "Cannot write next to the archive");
        return false;
    }
    std::ifstream in;
    if (exists) in.open(path, std::ios::binary);
    uint64_t position = 0;
    std::set<std::string> written;

    const auto writeLocal = [&](const ZipEntry &entry, const std::string &payload) {
        std::string header;
        put32(header, kLocalSignature);
        put16(header, 20);
        put16(header, static_cast<uint16_t>(entry.flags & ~kFlagDataDescriptor));
        put16(header, entry.method);
        put16(header, entry.modTime);
        put16(header, entry.modDate);
        put32(header, entry.crc);
        put32(header, static_cast<uint32_t>(entry.compressedSize));
        put32(header, static_cast<uint32_t>(entry.size));
        put16(header, static_cast<uint16_t>(entry.name.size()));
        put16(header, 0);
        header += entry.name;
        out.write(header.data(), static_cast<std::streamsize>(header.size()));
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        position += header.size() + payload.size();
    };
    const auto fail = [&](const std::string &message) {
        out.close();
        std::error_code ec;
        fs::remove(temporary, ec);
        setError(error, message);
        return false;
    };
    const auto compress = [](const std::string &content, ZipEntry *entry) {
        entry->size = content.size();
        entry->crc = crcOf(content);
        std::string deflated;
        std::string payload;
        if (!content.empty() && deflateRaw(content, &deflated) && deflated.size() < content.size()) {
            entry->method = 8;
            payload = std::move(deflated);
        } else {
            entry->method = 0;
            payload = content;
        }
        entry->compressedSize = payload.size();
        return payload;
    };

    for (const ZipEntry &original : source.entries()) {
        Record record;
        record.entry = original;
        record.newOffset = position;
        const auto replacement = replacements.find(original.name);
        std::string payload;
        if (replacement != replacements.end() && !original.directory) {
            payload = compress(replacement->second, &record.entry);
            dosTimeNow(&record.entry.modTime, &record.entry.modDate);
            written.insert(original.name);
        } else {
            unsigned char header[30];
            if (!readFile(in, original.localOffset, header, sizeof(header)) || u32(header) != kLocalSignature) {
                return fail("Damaged local header of " + original.name);
            }
            const uint64_t dataOffset = original.localOffset + 30 + u16(header + 26) + u16(header + 28);
            payload.resize(static_cast<size_t>(original.compressedSize));
            if (!payload.empty() && !readFile(in, dataOffset, payload.data(), payload.size())) {
                return fail("Truncated data of " + original.name);
            }
        }
        if (record.entry.size > 0xFFFFFFFEu || record.entry.compressedSize > 0xFFFFFFFEu || position > 0xFFFFFFFEu) {
            return fail("The archive is too large (ZIP64 is not supported when saving)");
        }
        writeLocal(record.entry, payload);
        records.push_back(std::move(record));
    }
    for (const auto &replacement : replacements) {
        if (written.count(replacement.first) || source.find(replacement.first)) continue;
        Record record;
        record.entry.name = replacement.first;
        record.entry.versionMadeBy = (3 << 8) | 20;
        record.entry.externalAttributes = 0100644u << 16;
        const std::string payload = compress(replacement.second, &record.entry);
        dosTimeNow(&record.entry.modTime, &record.entry.modDate);
        record.newOffset = position;
        writeLocal(record.entry, payload);
        records.push_back(std::move(record));
    }
    if (records.size() > 0xFFFE) return fail("Too many entries for a zip archive without ZIP64");

    const uint64_t directoryStart = position;
    std::string directory;
    for (const Record &record : records) {
        const ZipEntry &e = record.entry;
        put32(directory, kCentralSignature);
        put16(directory, e.versionMadeBy);
        put16(directory, 20);
        put16(directory, static_cast<uint16_t>(e.flags & ~kFlagDataDescriptor));
        put16(directory, e.method);
        put16(directory, e.modTime);
        put16(directory, e.modDate);
        put32(directory, e.crc);
        put32(directory, static_cast<uint32_t>(e.compressedSize));
        put32(directory, static_cast<uint32_t>(e.size));
        put16(directory, static_cast<uint16_t>(e.name.size()));
        put16(directory, 0);
        put16(directory, 0);
        put16(directory, 0);
        put16(directory, 0);
        put32(directory, e.externalAttributes);
        put32(directory, static_cast<uint32_t>(record.newOffset));
        directory += e.name;
    }
    std::string endRecord;
    put32(endRecord, kEndSignature);
    put16(endRecord, 0);
    put16(endRecord, 0);
    put16(endRecord, static_cast<uint16_t>(records.size()));
    put16(endRecord, static_cast<uint16_t>(records.size()));
    put32(endRecord, static_cast<uint32_t>(directory.size()));
    put32(endRecord, static_cast<uint32_t>(directoryStart));
    put16(endRecord, 0);
    out.write(directory.data(), static_cast<std::streamsize>(directory.size()));
    out.write(endRecord.data(), static_cast<std::streamsize>(endRecord.size()));
    out.flush();
    if (!out) return fail("Writing the archive failed (disk full?)");
    out.close();
    in.close();

    std::error_code ec;
    if (exists && backup) {
        const fs::path backupPath = path + ".bak";
        if (!fs::exists(backupPath)) fs::copy_file(path, backupPath, ec);
    }
    fs::rename(temporary, path, ec);
    if (ec) {
        fs::remove(temporary, ec);
        setError(error, "Cannot replace the archive: " + ec.message());
        return false;
    }
    return true;
}

} // namespace nbeditor
