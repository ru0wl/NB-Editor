// Tests for src/core/ZipArchive (no Qt required).
#include "../src/core/ZipArchive.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using nbeditor::ZipArchive;

namespace {
int failures = 0;
void check(bool condition, const std::string &message)
{
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}
std::string slurp(const std::filesystem::path &p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream b;
    b << f.rdbuf();
    return b.str();
}
} // namespace

int main(int argc, char **argv)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "nb_zip_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string archive = (dir / "mod.zip").string();

    std::string repetitive;
    for (int i = 0; i < 20000; ++i) repetitive += "node " + std::to_string(i) + ", 0, 1, 2\n";
    std::string binary;
    for (int i = 0; i < 5000; ++i) binary.push_back(static_cast<char>((i * 7919) & 0xFF));
    std::string error;
    check(ZipArchive::update(archive, {{"car.truck", repetitive}, {"mesh/body.mesh", binary}, {"empty.txt", ""}}, &error, false), "create: " + error);

    ZipArchive zip;
    check(zip.open(archive, &error), "open: " + error);
    check(zip.entries().size() == 3, "three entries");
    std::string data;
    check(zip.read("car.truck", &data, &error) && data == repetitive, "text round trip");
    check(zip.read("mesh/body.mesh", &data, &error) && data == binary, "binary round trip");
    check(zip.read("empty.txt", &data, &error) && data.empty(), "empty entry");
    const auto *truck = zip.find("car.truck");
    check(truck && truck->method == 8 && truck->compressedSize < truck->size / 4, "text is deflated");

    check(ZipArchive::update(archive, {{"car.truck", "edited\n"}, {"notes/readme.txt", "hello"}}, &error), "update: " + error);
    check(fs::exists(archive + ".bak"), "backup of the original is kept");
    ZipArchive updated;
    check(updated.open(archive, &error), "reopen: " + error);
    check(updated.entries().size() == 4, "four entries after the update");
    check(updated.read("car.truck", &data) && data == "edited\n", "replaced content");
    check(updated.read("mesh/body.mesh", &data) && data == binary, "untouched entry still intact");
    check(updated.read("notes/readme.txt", &data) && data == "hello", "added entry");
    ZipArchive backup;
    check(backup.open(archive + ".bak") && backup.read("car.truck", &data) && data == repetitive, "backup holds the first version");

    check(updated.extractAll((dir / "out").string(), &error), "extract: " + error);
    check(slurp(dir / "out" / "mesh" / "body.mesh") == binary, "extracted file");
    check(nbeditor::zipNameIsUnsafe("../x") && nbeditor::zipNameIsUnsafe("/etc/passwd") && nbeditor::zipNameIsUnsafe("a/../../b")
              && nbeditor::zipNameIsUnsafe("C:\\x") && !nbeditor::zipNameIsUnsafe("dir/file.txt"), "unsafe names");

    {
        std::ofstream bad(dir / "bad.zip", std::ios::binary);
        bad << "this is not a zip archive at all, only text of some length.....";
    }
    ZipArchive broken;
    check(!broken.open((dir / "bad.zip").string(), &error) && !error.empty(), "garbage is rejected");

    if (argc > 1) { // an archive made by another program
        ZipArchive foreign;
        check(foreign.open(argv[1], &error), std::string("foreign archive: ") + error);
        size_t files = 0;
        std::string main;
        for (const auto &entry : foreign.entries()) {
            if (entry.directory) continue;
            std::string content;
            check(foreign.read(entry, &content, &error), "read " + entry.name + ": " + error);
            ++files;
            if (main.empty() && entry.name.size() > 6 && entry.name.substr(entry.name.size() - 6) == ".truck") main = entry.name;
        }
        std::cout << "foreign archive: " << files << " files read\n";
        fs::copy_file(argv[1], dir / "copy.zip");
        if (!main.empty()) {
            std::string text;
            foreign.read(main, &text);
            check(ZipArchive::update((dir / "copy.zip").string(), {{main, text + "\n; edited by the test\n"}}, &error), "foreign update: " + error);
        }
    }
    fs::remove_all(dir / "out");
    if (failures == 0) std::cout << "zip tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
