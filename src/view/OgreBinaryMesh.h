#pragma once

// Native reader for OGRE binary .mesh files (MeshSerializer v1.4 .. v1.100).
//
// This file deliberately has no Qt dependency so it can be unit-tested on its
// own. It decodes only what NB Editor renders: positions, UV set 0 and triangle
// indices per submesh. Skeletons, LODs, edge lists, poses and animations are
// skipped by chunk length.
//
// UV coordinates are returned exactly as stored in the file (OGRE convention:
// v = 0 is the top row of the image). Converting to another convention is the
// caller's job.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nbeditor::ogre {

struct BinarySubmesh {
    std::string materialName;
    bool usesSharedVertices = true;
    // Local vertex data, only filled when usesSharedVertices is false.
    std::vector<float> positions; // x,y,z per vertex
    std::vector<float> uvs;       // u,v per vertex, empty if the mesh has no UV0
    // Triangle list. Strips and fans are already expanded.
    std::vector<std::uint32_t> indices;
};

struct BinaryMesh {
    std::vector<float> sharedPositions;
    std::vector<float> sharedUvs;
    std::vector<BinarySubmesh> submeshes;
    std::string serializerVersion; // e.g. "[MeshSerializer_v1.100]"
};

// Returns true on success. On failure `error` (if not null) explains why; the
// caller is expected to fall back to another import path.
bool readBinaryMesh(const std::uint8_t *data, std::size_t size, BinaryMesh *out,
                    std::string *error);

} // namespace nbeditor::ogre
