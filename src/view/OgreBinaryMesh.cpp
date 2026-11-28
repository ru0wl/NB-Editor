#include "OgreBinaryMesh.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace nbeditor::ogre {
namespace {

// Chunk ids from OgreMeshFileFormat.h
constexpr std::uint16_t kHeader = 0x1000;
constexpr std::uint16_t kMesh = 0x3000;
constexpr std::uint16_t kSubmesh = 0x4000;
constexpr std::uint16_t kSubmeshOperation = 0x4010;
constexpr std::uint16_t kSubmeshBoneAssignment = 0x4100;
constexpr std::uint16_t kSubmeshTextureAlias = 0x4200;
constexpr std::uint16_t kGeometry = 0x5000;
constexpr std::uint16_t kVertexDeclaration = 0x5100;
constexpr std::uint16_t kVertexElement = 0x5110;
constexpr std::uint16_t kVertexBuffer = 0x5200;
constexpr std::uint16_t kVertexBufferData = 0x5210;

// Vertex element types / semantics we care about
constexpr std::uint16_t kTypeFloat1 = 0;
constexpr std::uint16_t kTypeFloat2 = 1;
constexpr std::uint16_t kTypeFloat3 = 2;
constexpr std::uint16_t kTypeFloat4 = 3;
constexpr std::uint16_t kSemanticPosition = 1;
constexpr std::uint16_t kSemanticTexCoord = 7;

constexpr std::uint32_t kChunkHeaderSize = 6;
constexpr std::uint32_t kMaxVertices = 50'000'000;

struct Reader {
    const std::uint8_t *data = nullptr;
    std::size_t size = 0;
    std::size_t pos = 0;

    std::size_t remaining() const { return size - pos; }

    bool u8(std::uint8_t *v)
    {
        if (remaining() < 1) return false;
        *v = data[pos++];
        return true;
    }
    bool u16(std::uint16_t *v)
    {
        if (remaining() < 2) return false;
        *v = static_cast<std::uint16_t>(data[pos] | (data[pos + 1] << 8));
        pos += 2;
        return true;
    }
    bool u32(std::uint32_t *v)
    {
        if (remaining() < 4) return false;
        *v = static_cast<std::uint32_t>(data[pos]) | (static_cast<std::uint32_t>(data[pos + 1]) << 8)
            | (static_cast<std::uint32_t>(data[pos + 2]) << 16)
            | (static_cast<std::uint32_t>(data[pos + 3]) << 24);
        pos += 4;
        return true;
    }
    // OGRE strings in chunks are terminated by '\n'.
    bool line(std::string *out)
    {
        out->clear();
        while (pos < size) {
            const char c = static_cast<char>(data[pos++]);
            if (c == '\n') return true;
            out->push_back(c);
            if (out->size() > 4096) return false;
        }
        return false;
    }
};

struct Chunk {
    std::uint16_t id = 0;
    std::size_t bodyBegin = 0; // absolute offset of the first body byte
    std::size_t end = 0;       // absolute offset one past the chunk
};

// Reads a chunk header at the current position and consumes it. `end` is the
// declared end of the chunk, clamped to the file size.
bool readChunkHeader(Reader &r, Chunk *chunk)
{
    std::uint16_t id = 0;
    std::uint32_t length = 0;
    if (r.remaining() < kChunkHeaderSize) return false;
    if (!r.u16(&id) || !r.u32(&length)) return false;
    chunk->id = id;
    chunk->bodyBegin = r.pos;
    const std::size_t declared = r.pos - kChunkHeaderSize + length;
    chunk->end = (length < kChunkHeaderSize || declared > r.size) ? r.size : declared;
    return true;
}

// Looks at the next chunk id without consuming anything.
bool peekChunkId(const Reader &r, std::uint16_t *id)
{
    if (r.remaining() < kChunkHeaderSize) return false;
    *id = static_cast<std::uint16_t>(r.data[r.pos] | (r.data[r.pos + 1] << 8));
    return true;
}

// Skips a chunk whose header was already consumed, using its declared length.
// Fails when the length is nonsensical, which ends parsing of the sibling list.
bool skipChunkBody(Reader &r, std::size_t chunkStart, std::uint32_t declaredLength)
{
    if (declaredLength < kChunkHeaderSize) return false;
    const std::size_t end = chunkStart + declaredLength;
    if (end > r.size || end < chunkStart) return false;
    r.pos = end;
    return true;
}

struct VertexElement {
    std::uint16_t source = 0;
    std::uint16_t type = 0;
    std::uint16_t semantic = 0;
    std::uint16_t offset = 0;
    std::uint16_t index = 0;
};

struct VertexBuffer {
    std::uint16_t bindIndex = 0;
    std::uint16_t vertexSize = 0;
    std::size_t dataBegin = 0;
    bool hasData = false;
};

std::size_t typeByteSize(std::uint16_t type)
{
    switch (type) {
    case kTypeFloat1: return 4;
    case kTypeFloat2: return 8;
    case kTypeFloat3: return 12;
    case kTypeFloat4: return 16;
    default: return 0;
    }
}

float readFloat(const std::uint8_t *p)
{
    std::uint32_t bits = static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8)
        | (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool fail(std::string *error, const char *message)
{
    if (error) *error = message;
    return false;
}

// Reads the body of an M_GEOMETRY chunk (header already consumed).
//
// Real-world meshes (OGRE exporters of the v1.4 era, e.g. everything RoR ships)
// declare wrong lengths for container chunks such as M_MESH and M_SUBMESH, so
// like OGRE itself this reads sequentially by chunk id and never relies on the
// declared length of a container. Leaf sizes are derived from the vertex count.
bool readGeometryBody(Reader &r, std::vector<float> *positions, std::vector<float> *uvs,
                      std::string *error)
{
    std::uint32_t vertexCount = 0;
    if (!r.u32(&vertexCount)) return fail(error, "truncated geometry header");
    if (vertexCount == 0 || vertexCount > kMaxVertices) return fail(error, "implausible vertex count");

    std::vector<VertexElement> elements;
    std::vector<VertexBuffer> buffers;

    std::uint16_t nextId = 0;
    while (peekChunkId(r, &nextId) && (nextId == kVertexDeclaration || nextId == kVertexBuffer)) {
        const std::size_t chunkStart = r.pos;
        Chunk chunk;
        if (!readChunkHeader(r, &chunk)) return fail(error, "bad geometry sub-chunk");
        if (chunk.id == kVertexDeclaration) {
            while (r.pos + kChunkHeaderSize <= chunk.end) {
                const std::size_t elementStart = r.pos;
                Chunk element;
                if (!readChunkHeader(r, &element)) return fail(error, "bad vertex declaration");
                if (element.id == kVertexElement) {
                    VertexElement e;
                    if (!r.u16(&e.source) || !r.u16(&e.type) || !r.u16(&e.semantic)
                        || !r.u16(&e.offset) || !r.u16(&e.index)) {
                        return fail(error, "truncated vertex element");
                    }
                    elements.push_back(e);
                }
                r.pos = std::max(element.end, elementStart + kChunkHeaderSize);
            }
            r.pos = chunk.end;
        } else {
            VertexBuffer buffer;
            if (!r.u16(&buffer.bindIndex) || !r.u16(&buffer.vertexSize)) {
                return fail(error, "truncated vertex buffer header");
            }
            Chunk data;
            if (!readChunkHeader(r, &data) || data.id != kVertexBufferData) {
                return fail(error, "vertex buffer has no data chunk");
            }
            const std::size_t bytes = static_cast<std::size_t>(buffer.vertexSize) * vertexCount;
            if (buffer.vertexSize == 0 || bytes > r.remaining()) {
                return fail(error, "vertex buffer data is truncated");
            }
            buffer.dataBegin = r.pos;
            buffer.hasData = true;
            r.pos += bytes;
            buffers.push_back(buffer);
        }
        (void)chunkStart;
    }

    auto findBuffer = [&](std::uint16_t source) -> const VertexBuffer * {
        for (const VertexBuffer &b : buffers) {
            if (b.bindIndex == source && b.hasData) return &b;
        }
        return nullptr;
    };
    auto validateAccess = [&](const VertexElement &e, const VertexBuffer &b) {
        const std::size_t elementSize = typeByteSize(e.type);
        return elementSize != 0 && b.vertexSize >= e.offset + elementSize;
    };

    const VertexElement *positionElement = nullptr;
    const VertexElement *uvElement = nullptr;
    for (const VertexElement &e : elements) {
        if (e.semantic == kSemanticPosition && !positionElement) positionElement = &e;
        if (e.semantic == kSemanticTexCoord && e.index == 0 && !uvElement) uvElement = &e;
    }
    if (!positionElement) return fail(error, "geometry has no position element");
    if (positionElement->type != kTypeFloat3 && positionElement->type != kTypeFloat4) {
        return fail(error, "unsupported position format");
    }
    const VertexBuffer *positionBuffer = findBuffer(positionElement->source);
    if (!positionBuffer || !validateAccess(*positionElement, *positionBuffer)) {
        return fail(error, "position buffer missing or truncated");
    }

    positions->resize(static_cast<std::size_t>(vertexCount) * 3);
    for (std::uint32_t i = 0; i < vertexCount; ++i) {
        const std::uint8_t *p = r.data + positionBuffer->dataBegin
            + static_cast<std::size_t>(i) * positionBuffer->vertexSize + positionElement->offset;
        const float x = readFloat(p), y = readFloat(p + 4), z = readFloat(p + 8);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
            return fail(error, "non-finite vertex position");
        }
        (*positions)[i * 3] = x;
        (*positions)[i * 3 + 1] = y;
        (*positions)[i * 3 + 2] = z;
    }

    uvs->clear();
    if (uvElement && (uvElement->type == kTypeFloat2 || uvElement->type == kTypeFloat3
                      || uvElement->type == kTypeFloat4)) {
        const VertexBuffer *uvBuffer = findBuffer(uvElement->source);
        if (uvBuffer && validateAccess(*uvElement, *uvBuffer)) {
            uvs->resize(static_cast<std::size_t>(vertexCount) * 2);
            for (std::uint32_t i = 0; i < vertexCount; ++i) {
                const std::uint8_t *p = r.data + uvBuffer->dataBegin
                    + static_cast<std::size_t>(i) * uvBuffer->vertexSize + uvElement->offset;
                (*uvs)[i * 2] = readFloat(p);
                (*uvs)[i * 2 + 1] = readFloat(p + 4);
            }
        }
    }
    return true;
}

// Reads the body of an M_SUBMESH chunk (header already consumed).
bool readSubmeshBody(Reader &r, BinarySubmesh *submesh, std::string *error)
{
    std::uint8_t shared = 0, idx32 = 0;
    std::uint32_t indexCount = 0;
    if (!r.line(&submesh->materialName) || !r.u8(&shared) || !r.u32(&indexCount) || !r.u8(&idx32)) {
        return fail(error, "truncated submesh header");
    }
    submesh->usesSharedVertices = shared != 0;

    const std::size_t indexBytes = static_cast<std::size_t>(indexCount) * (idx32 ? 4 : 2);
    if (indexCount > kMaxVertices * 3U || indexBytes > r.remaining()) {
        return fail(error, "submesh index buffer is truncated");
    }
    std::vector<std::uint32_t> rawIndices(indexCount);
    for (std::uint32_t i = 0; i < indexCount; ++i) {
        if (idx32) {
            r.u32(&rawIndices[i]);
        } else {
            std::uint16_t v = 0;
            r.u16(&v);
            rawIndices[i] = v;
        }
    }

    // Children follow in file order; the first chunk that is not a known submesh
    // child belongs to the parent mesh and is left for the caller.
    std::uint16_t operation = 4; // OT_TRIANGLE_LIST
    std::uint16_t nextId = 0;
    while (peekChunkId(r, &nextId)
           && (nextId == kGeometry || nextId == kSubmeshOperation || nextId == kSubmeshBoneAssignment
               || nextId == kSubmeshTextureAlias)) {
        const std::size_t chunkStart = r.pos;
        Chunk sub;
        if (!readChunkHeader(r, &sub)) return fail(error, "bad submesh sub-chunk");
        if (sub.id == kGeometry) {
            if (submesh->usesSharedVertices) return fail(error, "submesh has both shared and local vertices");
            if (!readGeometryBody(r, &submesh->positions, &submesh->uvs, error)) return false;
        } else if (sub.id == kSubmeshOperation) {
            if (!r.u16(&operation)) return fail(error, "truncated submesh operation");
        } else {
            if (sub.end <= chunkStart || sub.end > r.size) return fail(error, "bad submesh sub-chunk length");
            r.pos = sub.end;
        }
    }
    if (!submesh->usesSharedVertices && submesh->positions.empty()) {
        return fail(error, "submesh has no local geometry");
    }

    switch (operation) {
    case 4: // triangle list
        for (std::size_t i = 0; i + 2 < rawIndices.size(); i += 3) {
            submesh->indices.insert(submesh->indices.end(), {rawIndices[i], rawIndices[i + 1], rawIndices[i + 2]});
        }
        break;
    case 5: // triangle strip
        for (std::size_t i = 0; i + 2 < rawIndices.size(); ++i) {
            const bool even = (i % 2) == 0;
            const std::uint32_t a = rawIndices[i];
            const std::uint32_t b = even ? rawIndices[i + 1] : rawIndices[i + 2];
            const std::uint32_t c = even ? rawIndices[i + 2] : rawIndices[i + 1];
            if (a == b || b == c || a == c) continue; // degenerate restart triangles
            submesh->indices.insert(submesh->indices.end(), {a, b, c});
        }
        break;
    case 6: // triangle fan
        for (std::size_t i = 1; i + 1 < rawIndices.size(); ++i) {
            submesh->indices.insert(submesh->indices.end(), {rawIndices[0], rawIndices[i], rawIndices[i + 1]});
        }
        break;
    default:
        return fail(error, "submesh does not contain triangles");
    }
    return true;
}

} // namespace

bool readBinaryMesh(const std::uint8_t *data, std::size_t size, BinaryMesh *out, std::string *error)
{
    if (!data || !out) return fail(error, "null input");
    *out = BinaryMesh{};

    Reader r;
    r.data = data;
    r.size = size;

    std::uint16_t headerId = 0;
    if (!r.u16(&headerId)) return fail(error, "file too small");
    if (headerId == 0x0010) return fail(error, "big-endian meshes are not supported");
    if (headerId != kHeader) return fail(error, "not an OGRE binary mesh");
    if (!r.line(&out->serializerVersion)) return fail(error, "missing serializer version");
    if (out->serializerVersion.find("[MeshSerializer_v") != 0) return fail(error, "unknown serializer header");

    std::uint16_t meshId = 0;
    if (!peekChunkId(r, &meshId) || meshId != kMesh) return fail(error, "no mesh chunk");
    Chunk meshChunk;
    if (!readChunkHeader(r, &meshChunk)) return fail(error, "bad mesh chunk");
    // The declared M_MESH length is unreliable in files written by old exporters
    // (it can overshoot the file by several percent); the chunk simply extends to
    // the end of the file, exactly as in OGRE's own reader.

    std::uint8_t skeletal = 0;
    if (!r.u8(&skeletal)) return fail(error, "truncated mesh chunk");

    while (r.remaining() >= kChunkHeaderSize) {
        std::uint16_t id = 0;
        peekChunkId(r, &id);
        if (id == kGeometry) {
            Chunk chunk;
            if (!readChunkHeader(r, &chunk)) return fail(error, "bad geometry chunk");
            if (!readGeometryBody(r, &out->sharedPositions, &out->sharedUvs, error)) return false;
        } else if (id == kSubmesh) {
            Chunk chunk;
            if (!readChunkHeader(r, &chunk)) return fail(error, "bad submesh chunk");
            BinarySubmesh submesh;
            if (!readSubmeshBody(r, &submesh, error)) return false;
            out->submeshes.push_back(std::move(submesh));
        } else {
            // Bounds, name table, edge lists, LODs, skeleton link, poses and
            // animations all have reliable leaf lengths. Stop quietly if one does
            // not: everything we need has been read by then.
            const std::size_t chunkStart = r.pos;
            Chunk chunk;
            if (!readChunkHeader(r, &chunk)) break;
            const std::uint32_t length = static_cast<std::uint32_t>(chunk.end - chunkStart);
            if (!skipChunkBody(r, chunkStart, length) || length < kChunkHeaderSize) break;
        }
    }

    if (out->submeshes.empty()) return fail(error, "mesh has no submeshes");
    for (const BinarySubmesh &submesh : out->submeshes) {
        if (submesh.usesSharedVertices && out->sharedPositions.empty()) {
            return fail(error, "submesh uses shared vertices but the mesh has none");
        }
    }
    return true;
}

} // namespace nbeditor::ogre
