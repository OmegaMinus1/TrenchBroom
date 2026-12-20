/*
 Copyright (C) 2026 the TrenchBroom PT fork contributors

 This file is part of TrenchBroom.

 TrenchBroom is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 TrenchBroom is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with TrenchBroom. If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include "vm/vec.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tb::mdl
{
class Node;

/**
 * The map as the path tracer (Q2RTX's q2pt library) takes it: triangles with materials,
 * plus the fog volumes. Built from TrenchBroom's nodes with no GL and no q2pt dependency.
 *
 * - Every visible brush face becomes a triangle fan, counter-clockwise seen from the front,
 *   with UVs in texture repeats as TrenchBroom's own renderer uses them.
 * - Faces nothing draws in the game are left out: SURF_NODRAW, clip, origin and hint
 *   brushes, trigger_* entities.
 * - fog_volume brush entities become fog boxes (the bounds of their brushes) instead of
 *   geometry, with the keys Q2RTX reads (color, half_extinction, softface).
 * - Materials are the distinct (name, surface flags, value) combinations.
 */
struct PathTraceScene
{
  struct Vertex
  {
    vm::vec3f position;
    vm::vec3f normal;
    vm::vec2f uv;
  };

  struct Material
  {
    std::string name;
    uint32_t surfaceFlags = 0;
    int32_t lightValue = 0;

    bool operator==(const Material&) const = default;
  };

  struct FogVolume
  {
    vm::vec3f mins, maxs;
    vm::vec3f color = {0.5f, 0.5f, 0.5f};
    float halfExtinction = 256.0f;
    int softface = 0;
  };

  std::vector<Material> materials;
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;          // 3 per triangle
  std::vector<uint32_t> materialIndices;  // 1 per triangle
  std::vector<FogVolume> fogVolumes;

  size_t triangleCount() const { return materialIndices.size(); }
};

/** Builds the scene from a node and its descendants, usually the world node. */
PathTraceScene buildPathTraceScene(const Node& root);

} // namespace tb::mdl
