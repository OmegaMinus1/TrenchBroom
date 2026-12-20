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
 *   with UVs in texture repeats (q2pt and Q2RTX's light polygons need repeats, not texels).
 * - Faces nothing draws in the game are left out: SURF_NODRAW, clip, origin and hint
 *   brushes, trigger_* entities.
 * - fog_volume brush entities become fog boxes (the bounds of their brushes) instead of
 *   geometry, with the keys Q2RTX reads (color, half_extinction, softface).
 * - Materials are the distinct (name, surface flags, value) combinations.
 * - `light` entities with N&C RT Light keys (_naclighttype, _nacdirection, ...) become
 *   lights; a `target` naming a target_lighttracker aims spots and directional lights at it.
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

  /** How a light's power changes over time: a Quake light style string, 'a' = 0 to
   * 'z' = full power. */
  struct LightStyle
  {
    std::string pattern;  // empty: always full power
    float hz = 30.0f;     // frames a second; 0 holds the first frame
    bool loop = true;     // false: play once and hold the last frame
    bool pingPong = false;

    /** The power, 0 to 1, after `seconds`. */
    float power(double seconds) const;

    bool operator==(const LightStyle&) const = default;
  };

  /**
   * An N&C RT Light: a `light` entity with any `_nac` key. The path tracer samples these
   * like the game's moving lights.
   */
  struct Light
  {
    enum class Kind
    {
      Sphere = 0,
      Spot = 1,
      Directional = 2,
    };

    Kind kind = Kind::Sphere;
    vm::vec3f origin;
    vm::vec3f color;      // _color times _naclightpow, unclamped
    float maxDistance = 1.0f;
    vm::vec3f direction = {0, 0, -1};  // the way the light travels
    float umbraAngle = 4.0f;           // degrees, outer half-angle
    float penumbraAngle = 3.0f;        // degrees, inner half-angle
    LightStyle style;
  };

  struct FogVolume
  {
    vm::vec3f mins, maxs;
    vm::vec3f color = {0.5f, 0.5f, 0.5f};
    float halfExtinction = 256.0f;
    int softface = 0;
  };

  std::vector<Material> materials;
  std::vector<Light> lights;
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;          // 3 per triangle
  std::vector<uint32_t> materialIndices;  // 1 per triangle
  std::vector<FogVolume> fogVolumes;

  /** Faces whose texture size was not known yet (textures load in the background): their
   * UVs assume 64x64. Build again once the textures are in. */
  size_t facesWithoutTextureSize = 0;

  size_t triangleCount() const { return materialIndices.size(); }
};

/** Quake 2's built-in light styles, by the `style` key; empty for unknown numbers. */
std::string_view builtInLightStyle(int style);

/** Builds the scene from a node and its descendants, usually the world node. */
PathTraceScene buildPathTraceScene(const Node& root);

} // namespace tb::mdl
