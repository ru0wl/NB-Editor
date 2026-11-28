# Submesh texture and asset-loading update

- Added a toolbar switch, `Submesh: On/Off`, independent of the `Cab` overlay and persisted in QSettings.
- Corrected OGRE `.material` block parsing, including inherited material names and texture lookup across resource roots.
- Added quoted `globals` material-name handling.
- Added cross-root OGRE material inheritance lookup.
- Moved `.mesh` import into a QtConcurrent worker so individual imports do not block the UI thread.
- Rebuilds GPU mesh batches after the first loaded file and then in small batches, so early models appear before the full queue completes.
- Caps startup parser diagnostics in the terminal to avoid spamming hundreds of warning lines.

The source archive cannot be compiled in this environment because the Qt6 development CMake package is not installed. It should be built and tested on the system where Qt6 and Assimp development packages are available. The original Polonez `.truck`, `.material`, and texture files were not present in the upload, so exact visual UV alignment for that vehicle is not confirmed here.
- UV lookup now preserves the first coordinate for a node within each submesh, matching `FlexObj::ComputeVertexPos()` in upstream Rigs of Rods instead of allowing later duplicate rows to overwrite the atlas mapping.
- The mesh manager distinguishes unresolved assets from assets whose path is resolved but whose asynchronous import is still pending; its status cells refresh while the queue runs.
- Failed path lookups are not cached, so a rescan can discover assets added/extracted while NB Editor remains open.

- Reworked mesh import to try Assimp directly first and run OGRE conversion tools only when direct import fails.
- Made shutdown cancel the active worker from `MainWindow::closeEvent`, wait for the current worker, disconnect its watcher, and prevent queued imports from starting after close.
- Rebuilds GPU geometry immediately after the first completed mesh, then in batches of eight, so a slow later asset does not hide all previously imported meshes.
- Ends a submesh's ownership when parsing moves to an unrelated top-level section; subsequent unrelated `cab` rows are no longer assigned the previous submesh UVs.
- Added a parser regression case for cab triangles after leaving a submesh section.
- Submesh rendering follows the documented RoR front/back rule: counter-clockwise front faces receive the atlas, back faces are hidden unless `backmesh` is set, in which case the reverse side is black. GPU batches remain separate per submesh because this flag is local to the submesh.
- Added per-submesh diagnostic samples (`firstCab` and ordered `firstUV` rows) so node/UV-range mismatches can be seen from the terminal instead of guessing at texture placement.


## Transparent submesh ordering and mesh-import compatibility

- Removed Assimp's optional `ImproveCacheLocality` and `OptimizeMeshes` post-processing stages. They are not required for display and can be disproportionately expensive on certain legacy/mod meshes.
- For submesh atlases containing alpha, split cab submeshes into triangle-sized transparent batches so the renderer sorts each triangle by its own center rather than sorting the whole submesh by one average center.
- Apply a small positive OpenGL polygon offset to submesh surfaces only. This prevents the collision surface from fighting with near-coplanar imported flexbody meshes; imported mesh surfaces retain the unmodified depth. The GL polygon-offset and cull state is explicitly disabled after each submesh draw.


## Mesh loading regression fix

Removed the one-child-process-per-mesh importer and its per-mesh hard timeout. The viewport runs `MeshAssetLoader::load()` in its existing QtConcurrent task, sharing the process-wide resource-index cache between mesh imports. This avoids rescanning all `.material` and texture files for each mesh and avoids JSON serialize/deserialize copies of every vertex and face. Known legacy OGRE serializer versions are converted before Assimp reads them, because Assimp can stall while parsing some of those versions. The converted result is cached on disk; modern mesh versions are imported directly. Closing NB Editor sets the cooperative cancel flag and waits for the in-process task; it no longer leaves a per-mesh NB Editor worker process running.


## Native OGRE XML path for legacy mesh serializers

- Legacy OGRE serializer versions recognized by the loader are sent through `OgreMeshUpgrader -V 1.8` first, then `OgreXMLConverter`, before Assimp. This is necessary because current OGRE's XML converter does not enable all pre-1.8 formats, while the upgrader does. The generated `.mesh.xml` is parsed directly for shared/local vertices, first UV channel, submesh material names, and triangle indices. This avoids asking Assimp to parse original binary versions that RoR's linked OGRE runtime can read but Assimp can stall on.
- The converted XML cache is retained under the Qt cache directory and reused on later loads.
- The former arbitrary 60-second converter timeout was removed; conversion remains cooperatively cancellable when the application closes. No 20-second mesh-import timeout is used to skip these assets.
- Non-legacy meshes still use Assimp, and now log their byte size and serialized header before the import attempt to identify any further format-specific bottleneck.
- If conversion tools are missing or reject a known legacy mesh, NB Editor reports the converter diagnostics instead of falling back into the unsafe Assimp read of the same binary file. Converter inputs use absolute source paths so changing the child-process working directory to the cache cannot break relative paths.


## Follow-up: native OGRE texture UVs and flexbody tire previews

- OGRE XML geometry import now merges separate vertex buffers by vertex index. OGRE's XML serializer writes a vertexbuffer per hardware-buffer binding, so UV-only buffers must update existing vertices instead of being discarded; the first UV-bearing buffer is used as UV channel 0. This prevents texture coordinates from collapsing to `(0, 0)` or appearing misaligned on assets with split position/UV buffers.
- Flexbody tire meshes attached to the same axle node pair as `meshwheels`/`meshwheels2` are now recognized as wheel meshes. They use the paired wheel's anchor nodes and tire radius, so a generated `forset` node such as `306` or `370` is not incorrectly required to exist in the static truck node list. This is a static preview approximation of RoR's deformation-driven flexbody tire rendering, not a full solver for arbitrary `forset` deformation.
- Parser regression coverage checks the flexbody-tire-to-meshwheel association. The full Qt6 build and visual validation still need to be run on a system with the Qt6 development SDK and the vehicle's `.mesh`/material assets.


## Legacy OGRE texture-mapping follow-up

- Changed the preferred import path for legacy binary meshes: `OgreMeshUpgrader` first converts them to OGRE v1.8, and Assimp imports that upgraded binary so its complete OGRE vertex-declaration, UV-channel, and material-slot handling is retained.
- The direct XML geometry reader is now a secondary compatibility path only when the upgrader can produce XML but not an upgraded binary, or when Assimp rejects the upgraded binary.
- Crucially, the original legacy binary is never sent to Assimp as a fallback, avoiding the previously observed stall.
- Added `ROUTE_ASSIMP_UPGRADED` / `ROUTE_OGRE_XML_FALLBACK` logs to identify which path each asset uses.
- Visual texture alignment still requires checking against the vehicle's actual mesh/material assets; those files are not part of this source bundle.


## Legacy mesh compatibility follow-up (fix5)

- Keep the upgraded-binary Assimp path for legacy assets to preserve texture coordinates and material handling.
- Route the five previously problematic Pajero accessories (`MMCP-SKIDPC1.mesh`, `MMCP-SNORKEL.mesh`, `MMCP-ARBFB.mesh`, `MMCP-ROCKS1.mesh`, and `MMCP-ROOFRACK.mesh`) directly through the OGRE XML compatibility path, because these specific assets may stall Assimp even after binary upgrade.
- The original legacy binary is never passed to Assimp for these five assets. Added `ROUTE_OGRE_XML_COMPAT` diagnostics to distinguish this path from the normal `ROUTE_ASSIMP_UPGRADED` route.
- This is a targeted workaround for the five observed meshes; actual rendering still needs to be checked against the user's installed Pajero assets.


## OGRE-import / NB Editor-OpenGL renderer boundary

- All binary `.mesh` files now use the OGRE conversion tools and NB Editor's XML reader; no OGRE `.mesh` is passed to Assimp. Legacy serializers try `OgreMeshUpgrader -V 1.8` first, then the upgraded mesh is converted to XML. Modern serializers are tried directly with `OgreXMLConverter`.
- `.mesh.xml` files are parsed directly. Shared and per-submesh vertices, UV0, material names, and triangle indices are copied into NB Editor-owned `MeshGeometry` vectors. The existing OpenGL viewport remains responsible for rendering and texture upload; OGRE never creates a render window or draws frames.
- Assimp remains only for non-OGRE interchange formats such as OBJ, DAE, glTF/GLB, 3DS, and FBX.
- Conversion output remains cached by source path, size, and modification time; the source assets are not modified. The cache is reused on subsequent loads.
