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
#include <cmath>
#include <map>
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

std::optional<vm::vec3f> parseVec3(const std::string* value)
{
  if (!value)
  {
    return std::nullopt;
  }
  auto in = std::istringstream{*value};
  auto v = vm::vec3f{};
  if (in >> v[0] >> v[1] >> v[2])
  {
    return v;
  }
  return std::nullopt;
}

bool isNacLight(const Entity& entity)
{
  if (entity.classname() != "light")
  {
    return false;
  }
  for (const auto& property : entity.properties())
  {
    if (startsWith(property.key(), "_nac"))
    {
      return true;
    }
  }
  return false;
}

vm::vec3f entityCenter(const EntityNode& node)
{
  return node.hasChildren() ? vm::vec3f{node.logicalBounds().center()}
                            : vm::vec3f{node.entity().origin()};
}

class Builder
{
public:
  PathTraceScene scene;

  std::vector<const EntityNode*> lights;
  std::map<std::string, const EntityNode*, std::less<>> named;

  void addEntity(const EntityNode& entityNode)
  {
    const auto& entity = entityNode.entity();
    if (const auto* name = entity.property("targetname"); name && !name->empty())
    {
      named.emplace(*name, &entityNode);
    }
    if (isNacLight(entity) && entityNode.visible())
    {
      lights.push_back(&entityNode);
    }
  }

  void addLights()
  {
    for (const auto* node : lights)
    {
      scene.lights.push_back(makeLight(node->entity()));
    }
  }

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
  float floatKey(const Entity& entity, const std::string& key, const float fallback) const
  {
    return parseFloat(entity.property(key)).value_or(fallback);
  }

  std::optional<vm::vec3f> trackerPosition(const Entity& light) const
  {
    const auto* target = light.property("target");
    if (!target || target->empty())
    {
      return std::nullopt;
    }
    const auto it = named.find(*target);
    if (it == named.end() || it->second->entity().classname() != "target_lighttracker")
    {
      return std::nullopt;
    }
    const auto& tracker = it->second->entity();
    if (floatKey(tracker, "ltMode", 0.0f) == 1.0f)
    {
      // mode 1: the entity it moves with, plus the mapper's offset
      auto base = entityCenter(*it->second);
      if (const auto* movewith = tracker.property("movewith"))
      {
        if (const auto m = named.find(*movewith); m != named.end())
        {
          base = entityCenter(*m->second);
        }
      }
      return base + parseVec3(tracker.property("ltAttachOffset")).value_or(vm::vec3f{});
    }
    return entityCenter(*it->second);
  }

  PathTraceScene::Light makeLight(const Entity& entity) const
  {
    using Kind = PathTraceScene::Light::Kind;
    auto light = PathTraceScene::Light{};
    const auto type = int(floatKey(entity, "_naclighttype", 0.0f));
    light.kind = type == 1 ? Kind::Spot : type == 2 ? Kind::Directional : Kind::Sphere;
    light.origin = vm::vec3f{entity.origin()};

    const auto color = parseVec3(entity.property("_color")).value_or(vm::vec3f{1, 1, 1});
    light.color = color * floatKey(entity, "_naclightpow", 1.0f);
    light.maxDistance =
      floatKey(entity, "_naclightmax", light.kind == Kind::Spot ? 100.0f : 1.0f);
    light.umbraAngle = std::clamp(floatKey(entity, "_nacumbraangle", 4.0f), 0.0f, 90.0f);
    light.penumbraAngle =
      std::clamp(floatKey(entity, "_nacpenumbraangle", 3.0f), 0.0f, light.umbraAngle);

    // _nacdirection points back at the light (Down = 0 0 1)
    auto direction = -parseVec3(entity.property("_nacdirection")).value_or(vm::vec3f{0, 0, 1});
    if (const auto tracker = trackerPosition(entity))
    {
      direction = *tracker - light.origin;
    }
    light.direction =
      vm::squared_length(direction) > 0.0f ? vm::normalize(direction) : vm::vec3f{0, 0, -1};

    auto& style = light.style;
    style.hz = std::clamp(floatKey(entity, "_nacHz", 30.0f), 0.0f, 1000.0f);
    style.loop = floatKey(entity, "_nacCustomLoopEnabled", 1.0f) != 0.0f;
    style.pingPong = floatKey(entity, "_nacCustomToggleEnabled", 0.0f) != 0.0f;
    const auto* custom = entity.property("_nacCustom");
    if (custom && !custom->empty() && floatKey(entity, "_nacCustomEnabled", 0.0f) != 0.0f)
    {
      style.pattern = *custom;
    }
    else
    {
      // style 0 is a steady light: full power
      const auto preset = int(floatKey(entity, "style", 0.0f));
      style.pattern = preset != 0 ? std::string{builtInLightStyle(preset)} : std::string{};
    }
    return light;
  }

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

    // with no texture loaded yet, uvCoords are in texels (a 1x1 texture): assume Quake 2's
    // usual 64x64 rather than send hundreds of repeats
    constexpr auto assumedTextureSize = 64.0f;
    const auto sizeKnown = face.textureSize() != vm::vec2f{1, 1};
    if (!sizeKnown)
    {
      ++scene.facesWithoutTextureSize;
    }
    for (const auto& p : positions)
    {
      const auto uv = face.uvCoords(p);
      scene.vertices.push_back(
        {vm::vec3f{p}, vm::vec3f{normal}, sizeKnown ? uv : uv / assumedTextureSize});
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

float PathTraceScene::LightStyle::power(const double seconds) const
{
  if (pattern.empty())
  {
    return 1.0f;
  }
  const auto n = int64_t(pattern.size());
  auto frame = hz > 0.0f ? int64_t(std::floor(std::max(seconds, 0.0) * double(hz))) : 0;
  if (pingPong && n > 1)
  {
    const auto period = 2 * n - 2;
    frame = loop ? frame % period : std::min(frame, period);
    frame = frame < n ? frame : period - frame;
  }
  else
  {
    frame = loop ? frame % n : std::min(frame, n - 1);
  }
  const auto c = std::tolower(static_cast<unsigned char>(pattern[size_t(frame)]));
  return std::clamp(float(c - 'a') / 25.0f, 0.0f, 1.0f);
}

std::string_view builtInLightStyle(const int style)
{
  // Quake 2's worldspawn light styles
  switch (style)
  {
  case 0:
    return "m";
  case 1:
    return "mmnmmommommnonmmonqnmmo";
  case 2:
    return "abcdefghijklmnopqrstuvwxyzyxwvutsrqponmlkjihgfedcba";
  case 3:
    return "mmmmmaaaaammmmmaaaaaabcdefgabcdefg";
  case 4:
    return "mamamamamama";
  case 5:
    return "jklmnopqrstuvwxyzyxwvutsrqponmlkj";
  case 6:
    return "nmonqnmomnmomomno";
  case 7:
    return "mmmaaaabcdefgmmmmaaaammmaamm";
  case 8:
    return "mmmaaammmaaammmabcdefaaaammmmabcdefmmmaaaa";
  case 9:
    return "aaaaaaaazzzzzzzz";
  case 10:
    return "mmamammmmammamamaaamammma";
  case 11:
    return "abcdefghijklmnopqrrqponmlkjihgfedcba";
  case 63:
    return "a";
  default:
    return {};
  }
}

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
      builder.addEntity(entityNode);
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
  builder.addLights();
  return std::move(builder.scene);
}

} // namespace tb::mdl
