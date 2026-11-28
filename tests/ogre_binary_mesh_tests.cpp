// Standalone (no Qt) tests for the native OGRE binary .mesh reader.
// The byte layout is built by hand following OgreMeshSerializerImpl.

#include "view/OgreBinaryMesh.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using nbeditor::ogre::BinaryMesh;
using nbeditor::ogre::readBinaryMesh;

namespace {

using Bytes = std::vector<std::uint8_t>;

void put16(Bytes &b, std::uint16_t v) { b.push_back(v & 0xff); b.push_back(v >> 8); }
void put32(Bytes &b, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void putFloat(Bytes &b, float f)
{
    std::uint32_t bits;
    std::memcpy(&bits, &f, 4);
    put32(b, bits);
}
void putLine(Bytes &b, const std::string &s)
{
    for (char c : s) b.push_back(static_cast<std::uint8_t>(c));
    b.push_back('\n');
}

Bytes chunk(std::uint16_t id, const Bytes &body)
{
    Bytes out;
    put16(out, id);
    put32(out, static_cast<std::uint32_t>(body.size() + 6));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}
void append(Bytes &dst, const Bytes &src) { dst.insert(dst.end(), src.begin(), src.end()); }

struct Element { std::uint16_t source, type, semantic, offset, index; };

// vertexcount + declaration + one buffer per source
Bytes geometry(std::uint32_t count, const std::vector<Element> &elements,
               const std::vector<std::pair<std::uint16_t, Bytes>> &buffers, std::uint16_t vertexSize0,
               std::uint16_t vertexSize1 = 0)
{
    Bytes body;
    put32(body, count);
    Bytes decl;
    for (const Element &e : elements) {
        Bytes eb;
        put16(eb, e.source); put16(eb, e.type); put16(eb, e.semantic); put16(eb, e.offset); put16(eb, e.index);
        append(decl, chunk(0x5110, eb));
    }
    append(body, chunk(0x5100, decl));
    for (const auto &buf : buffers) {
        Bytes bb;
        put16(bb, buf.first);
        put16(bb, buf.first == 0 ? vertexSize0 : vertexSize1);
        append(bb, chunk(0x5210, buf.second));
        append(body, chunk(0x5200, bb));
    }
    return chunk(0x5000, body);
}

Bytes submesh(const std::string &material, bool shared, const std::vector<std::uint32_t> &indices,
              bool idx32, const Bytes &localGeometry, int operation)
{
    Bytes body;
    putLine(body, material);
    body.push_back(shared ? 1 : 0);
    put32(body, static_cast<std::uint32_t>(indices.size()));
    body.push_back(idx32 ? 1 : 0);
    for (std::uint32_t i : indices) {
        if (idx32) put32(body, i); else put16(body, static_cast<std::uint16_t>(i));
    }
    append(body, localGeometry);
    if (operation != 4) {
        Bytes op;
        put16(op, static_cast<std::uint16_t>(operation));
        append(body, chunk(0x4010, op));
    }
    return chunk(0x4000, body);
}

Bytes file(const std::string &version, const Bytes &meshBody)
{
    Bytes out;
    put16(out, 0x1000);
    putLine(out, version);
    Bytes body;
    body.push_back(0); // skeletallyAnimated
    append(body, meshBody);
    append(out, chunk(0x3000, body));
    return out;
}

int failures = 0;
void expect(bool ok, const char *what)
{
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-6f; }

} // namespace

int main()
{
    // Shared geometry: positions and UVs in two separate hardware buffers.
    Bytes posBuf, uvBuf;
    const float pos[4][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int i = 0; i < 4; ++i) {
        for (float f : pos[i]) putFloat(posBuf, f);
        for (float f : uv[i]) putFloat(uvBuf, f);
    }
    const Bytes shared = geometry(4, {{0, 2, 1, 0, 0}, {1, 1, 7, 0, 0}}, {{0, posBuf}, {1, uvBuf}}, 12, 8);

    // Local geometry: interleaved position + normal + uv in one buffer.
    Bytes interleaved;
    const float lp[3][3] = {{0, 0, 1}, {1, 0, 1}, {0.5f, 1, 1}};
    const float luv[3][2] = {{0.1f, 0.2f}, {0.8f, 0.2f}, {0.5f, 0.9f}};
    for (int i = 0; i < 3; ++i) {
        for (float f : lp[i]) putFloat(interleaved, f);
        putFloat(interleaved, 0); putFloat(interleaved, 0); putFloat(interleaved, 1); // normal
        for (float f : luv[i]) putFloat(interleaved, f);
    }
    const Bytes local = geometry(3, {{0, 2, 1, 0, 0}, {0, 2, 4, 12, 0}, {0, 1, 7, 24, 0}},
                                 {{0, interleaved}}, 32);

    Bytes meshBody;
    append(meshBody, shared);
    append(meshBody, submesh("BodyAtlas", true, {0, 1, 2, 0, 2, 3}, false, {}, 4));
    append(meshBody, submesh("GlassAtlas", false, {0, 1, 2}, true, local, 4));
    // A chunk we do not understand must simply be skipped (M_MESH_BOUNDS-like).
    Bytes junk(28, 0xAB);
    append(meshBody, chunk(0x9000, junk));

    for (const char *version : {"[MeshSerializer_v1.100]", "[MeshSerializer_v1.8]", "[MeshSerializer_v1.40]"}) {
        const Bytes data = file(version, meshBody);
        BinaryMesh mesh;
        std::string error;
        const bool ok = readBinaryMesh(data.data(), data.size(), &mesh, &error);
        expect(ok, "valid mesh should parse");
        if (!ok) { std::fprintf(stderr, "  error: %s (%s)\n", error.c_str(), version); continue; }
        expect(mesh.submeshes.size() == 2, "two submeshes");
        expect(mesh.sharedPositions.size() == 12 && mesh.sharedUvs.size() == 8,
               "shared positions and UVs merged from separate buffers");
        expect(near(mesh.sharedUvs[4], 1.0f) && near(mesh.sharedUvs[5], 1.0f), "raw UV preserved");
        expect(mesh.submeshes[0].materialName == "BodyAtlas", "material name 0");
        expect(mesh.submeshes[0].indices.size() == 6, "16-bit indices");
        expect(!mesh.submeshes[1].usesSharedVertices && mesh.submeshes[1].positions.size() == 9,
               "local vertices");
        expect(mesh.submeshes[1].uvs.size() == 6 && near(mesh.submeshes[1].uvs[0], 0.1f)
                   && near(mesh.submeshes[1].uvs[5], 0.9f), "interleaved local UV");
        expect(mesh.submeshes[1].indices.size() == 3, "32-bit indices");
    }

    { // triangle strip and fan
        Bytes body;
        append(body, shared);
        append(body, submesh("Strip", true, {0, 1, 3, 2}, false, {}, 5));
        append(body, submesh("Fan", true, {0, 1, 2, 3}, false, {}, 6));
        const Bytes data = file("[MeshSerializer_v1.8]", body);
        BinaryMesh mesh;
        expect(readBinaryMesh(data.data(), data.size(), &mesh, nullptr), "strip/fan parse");
        expect(mesh.submeshes.size() == 2 && mesh.submeshes[0].indices.size() == 6
                   && mesh.submeshes[1].indices.size() == 6, "strip and fan expand to 2 triangles");
        // strip winding: (0,1,3) then (1,2,3) flipped back to consistent order
        expect(mesh.submeshes[0].indices[3] == 1 && mesh.submeshes[0].indices[4] == 2
                   && mesh.submeshes[0].indices[5] == 3, "strip winding alternates");
    }

    { // truncated file and garbage must fail cleanly, not crash
        const Bytes data = file("[MeshSerializer_v1.8]", meshBody);
        for (std::size_t cut : {std::size_t(1), std::size_t(10), data.size() / 2}) {
            BinaryMesh mesh;
            std::string error;
            expect(!readBinaryMesh(data.data(), cut, &mesh, &error), "truncated file is rejected");
        }
        const Bytes garbage(64, 0x41);
        BinaryMesh mesh;
        expect(!readBinaryMesh(garbage.data(), garbage.size(), &mesh, nullptr), "garbage is rejected");
    }

    { // Real v1.40 exporter output declares wrong lengths for M_MESH and M_SUBMESH
      // (found in every mesh of a real vehicle pack). The reader must not rely on them.
        Bytes data = file("[MeshSerializer_v1.40]", meshBody);
        const std::size_t headerLen = 2 + std::strlen("[MeshSerializer_v1.40]") + 1;
        // M_MESH length: overshoot the file by ~5 percent like the real files do
        const std::uint32_t meshLen = static_cast<std::uint32_t>(data.size() - headerLen + 200);
        for (int i = 0; i < 4; ++i) data[headerLen + 2 + i] = static_cast<std::uint8_t>(meshLen >> (8 * i));
        BinaryMesh mesh;
        std::string error;
        const bool ok = readBinaryMesh(data.data(), data.size(), &mesh, &error);
        expect(ok, "mesh with an overshooting M_MESH length should parse");
        if (!ok) std::fprintf(stderr, "  error: %s\n", error.c_str());
        expect(mesh.submeshes.size() == 2, "all submeshes found despite the bad M_MESH length");
    }

    { // M_SUBMESH length that does not cover its own children
        Bytes body;
        append(body, shared);
        Bytes sub = submesh("Short", true, {0, 1, 2}, false, {}, 4);
        // Declared length covers only the 6 byte header
        sub[2] = 6; sub[3] = 0; sub[4] = 0; sub[5] = 0;
        append(body, sub);
        append(body, chunk(0x9000, Bytes(28, 0)));
        Bytes data = file("[MeshSerializer_v1.40]", body);
        BinaryMesh mesh;
        std::string error;
        expect(readBinaryMesh(data.data(), data.size(), &mesh, &error) && mesh.submeshes.size() == 1
                   && mesh.submeshes[0].indices.size() == 3,
               "submesh with a too-short declared length still parses");
    }

    { // corrupt vertex count must fail instead of reading out of bounds
        Bytes bad = shared;
        bad[6] = 0xff; bad[7] = 0xff; bad[8] = 0xff; bad[9] = 0x0f; // vertexCount = 268435455
        Bytes body;
        append(body, bad);
        append(body, submesh("X", true, {0, 1, 2}, false, {}, 4));
        const Bytes data = file("[MeshSerializer_v1.8]", body);
        BinaryMesh mesh;
        expect(!readBinaryMesh(data.data(), data.size(), &mesh, nullptr), "implausible vertex count is rejected");
    }

    if (failures == 0) std::puts("OGRE binary mesh reader tests passed");
    return failures == 0 ? 0 : 1;
}
