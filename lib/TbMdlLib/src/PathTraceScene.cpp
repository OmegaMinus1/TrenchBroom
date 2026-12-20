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

#include "mdl/PathTraceScene.h"

#include "mdl/Brush.h"
#include "mdl/BrushFace.h"
#include "mdl/BrushNode.h"
#include "mdl/Entity.h"
#include "mdl/EntityNode.h"
#include "mdl/GroupNode.h"
#include "mdl/LayerNode.h"
#include "mdl/PatchNode.h"
#include "mdl/WorldNode.h"

#include "kd/overload.h"

#include "vm/bbox.h"
#include "vm/vec.h"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <sstream>

namespace tb::mdl
{
namespace
{

// Quake 2 surface flags and contents (q_shared.h)
constexpr auto SurfNodraw = 0x80;
constexpr auto ContentsPlayerClip = 0x10000;
constexpr auto ContentsMonsterClip = 0x20000;
constexpr auto ContentsOrigin = 0x1000000;

bool startsWith(const std::string_view s, const std::string_view prefix)
{
  return s.size() >= prefix.size()
         && std::equal(prefix.begin(), prefix.end(), s.begin(), [](char a, char b) {
              return std::tolower(static_cast<unsigned char>(a))
                     == std::tolower(static_cast<unsigned char>(b));
            });
}

bool isToolMaterial(const std::string& materialName)
{
  // the last path component: e1u1/clip, common/trigger, ...
  const auto slash = materialName.find_last_of('/');
  const auto base =
    std::string_view{materialName}.substr(slash == std::string::npos ? 0 : slash + 1);
  for (const auto prefix : {"clip", "trigger", "origin", "hint", "skip"})
  {
    if (startsWith(base, prefix))
    {
      return true;
    }
  }
  return false;
}

bool drawsNothing(const BrushFace& face)
{
  return (face.resolvedSurfaceFlags() & SurfNodraw) != 0
         || (face.resolvedSurfaceContents()
             & (ContentsPlayerClip | ContentsMonsterClip | ContentsOrigin))
              != 0
         || isToolMaterial(face.materialName());
}

std::optional<float> parseFloat(const std::string* value)
{
  if (!value)
  {
    return std::nullopt;
  }
  char* end = nullptr;
  const auto f = std::strtof(value->c_str(), &end);
  return end != value->c_str() ? std::optional{f} : std::nullopt;
}

class Builder
{
public:
  PathTraceScene scene;

  void addBrush(const Brush& brush)
  {
    for (const auto& face : brush.faces())
    {
      if (!drawsNothing(face))
      {
        addFace(face);
      }
    }
  }

  void addFogVolume(const EntityNode& entityNode)
  {
    auto bounds = std::optional<vm::bbox3d>{};
    entityNode.visitChildren(kdl::overload(
      [&](const BrushNode& brushNode) {
        const auto& b = brushNode.brush().bounds();
        bounds = bounds ? vm::merge(*bounds, b) : b;
      },
      [](const WorldNode&) {},
      [](const LayerNode&) {},
      [](const GroupNode&) {},
      [](const EntityNode&) {},
      [](const PatchNode&) {}));
    if (!bounds)
    {
      return;
    }

    const auto& entity = entityNode.entity();
    auto fog = PathTraceScene::FogVolume{};
    fog.mins = vm::vec3f{bounds->min};
    fog.maxs = vm::vec3f{bounds->max};
    if (const auto* color = entity.property("color"))
    {
      auto in = std::istringstream{*color};
      auto c = vm::vec3f{};
      if (in >> c[0] >> c[1] >> c[2])
      {
        fog.color = c;
      }
    }
    if (const auto h = parseFloat(entity.property("half_extinction")); h && *h > 0.0f)
    {
      fog.halfExtinction = *h;
    }
    if (const auto s = parseFloat(entity.property("softface")); s && *s >= 0 && *s <= 6)
    {
      fog.softface = static_cast<int>(*s);
    }
    scene.fogVolumes.push_back(fog);
  }

private:
  uint32_t materialIndex(const BrushFace& face)
  {
    auto material = PathTraceScene::Material{
      face.materialName(),
      static_cast<uint32_t>(face.resolvedSurfaceFlags()) & 0xff,
      static_cast<int32_t>(face.resolvedSurfaceValue()),
    };
    const auto it = std::ranges::find(scene.materials, material);
    if (it != scene.materials.end())
    {
      return static_cast<uint32_t>(it - scene.materials.begin());
    }
    scene.materials.push_back(std::move(material));
    return static_cast<uint32_t>(scene.materials.size() - 1);
  }

  void addFace(const BrushFace& face)
  {
    const auto positions = face.vertexPositions();
    if (positions.size() < 3)
    {
      return;
    }

    const auto normal = face.normal();
    const auto material = materialIndex(face);
    const auto base = static_cast<uint32_t>(scene.vertices.size());
    for (const auto& p : positions)
    {
      scene.vertices.push_back({vm::vec3f{p}, vm::vec3f{normal}, face.uvCoords(p)});
    }

    // the boundary's order may be either way round: make the triangles counter-clockwise
    // seen from the front
    const auto e1 = positions[1] - positions[0];
    const auto e2 = positions[2] - positions[0];
    const auto ccw = vm::dot(vm::cross(e1, e2), normal) >= 0.0;
    for (size_t i = 1; i + 1 < positions.size(); ++i)
    {
      const auto a = base;
      const auto b = base + static_cast<uint32_t>(ccw ? i : i + 1);
      const auto c = base + static_cast<uint32_t>(ccw ? i + 1 : i);
      scene.indices.insert(scene.indices.end(), {a, b, c});
      scene.materialIndices.push_back(material);
    }
  }
};

} // namespace

PathTraceScene buildPathTraceScene(const Node& root)
{
  auto builder = Builder{};
  root.accept(kdl::overload(
    [&](auto&& thisLambda, const WorldNode& worldNode) {
      worldNode.visitChildren(thisLambda);
    },
    [&](auto&& thisLambda, const LayerNode& layerNode) {
      if (layerNode.visible())
      {
        layerNode.visitChildren(thisLambda);
      }
    },
    [&](auto&& thisLambda, const GroupNode& groupNode) {
      if (groupNode.visible())
      {
        groupNode.visitChildren(thisLambda);
      }
    },
    [&](auto&& thisLambda, const EntityNode& entityNode) {
      const auto& classname = entityNode.entity().classname();
      if (classname == "fog_volume")
      {
        builder.addFogVolume(entityNode);
      }
      else if (!startsWith(classname, "trigger_") && entityNode.visible())
      {
        entityNode.visitChildren(thisLambda);
      }
    },
    [&](const BrushNode& brushNode) {
      if (brushNode.visible())
      {
        builder.addBrush(brushNode.brush());
      }
    },
    [](const PatchNode&) {}));
  return std::move(builder.scene);
}

} // namespace tb::mdl
