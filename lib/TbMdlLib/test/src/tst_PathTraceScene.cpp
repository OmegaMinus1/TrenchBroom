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

#include "mdl/Brush.h"
#include "mdl/BrushBuilder.h"
#include "mdl/BrushFace.h"
#include "mdl/BrushNode.h"
#include "mdl/Entity.h"
#include "mdl/EntityNode.h"
#include "mdl/LayerNode.h"
#include "mdl/MapFormat.h"
#include "mdl/PathTraceScene.h"
#include "mdl/SurfaceAttributes.h"
#include "mdl/WorldNode.h"

#include "kd/result.h"

#include "vm/vec.h"

#include <algorithm>
#include <cmath>

#include <catch2/catch_test_macros.hpp>

namespace tb::mdl
{
namespace
{
const auto worldBounds = vm::bbox3d{4096.0};

Brush cuboid(const vm::bbox3d& bounds, const std::string& material)
{
  return BrushBuilder{MapFormat::Quake2, worldBounds}.createCuboid(bounds, material)
         | kdl::value();
}

std::unique_ptr<BrushNode> brushNode(const vm::bbox3d& bounds, const std::string& material)
{
  return std::make_unique<BrushNode>(cuboid(bounds, material));
}
} // namespace

TEST_CASE("PathTraceScene")
{
  auto world = WorldNode{{}, {}, MapFormat::Quake2};
  auto& layer = *world.defaultLayer();

  SECTION("a cuboid becomes 12 counter-clockwise triangles")
  {
    layer.addChild(brushNode({{0, 0, 0}, {64, 32, 16}}, "e1u1/metal1_1"));
    const auto scene = buildPathTraceScene(world);

    CHECK(scene.triangleCount() == 12);
    CHECK(scene.indices.size() == 36);
    REQUIRE(scene.materials.size() == 1);
    CHECK(scene.materials[0].name == "e1u1/metal1_1");

    for (size_t t = 0; t < scene.triangleCount(); ++t)
    {
      const auto& a = scene.vertices[scene.indices[t * 3 + 0]];
      const auto& b = scene.vertices[scene.indices[t * 3 + 1]];
      const auto& c = scene.vertices[scene.indices[t * 3 + 2]];
      const auto n = vm::cross(b.position - a.position, c.position - a.position);
      CHECK(vm::dot(n, a.normal) > 0.0f);
      // outward: the normal points away from the cuboid's centre
      CHECK(vm::dot(a.normal, a.position - vm::vec3f{32, 16, 8}) > 0.0f);
    }
  }

  SECTION("UVs with no texture loaded assume 64x64")
  {
    // no material: TrenchBroom's texture size is 1x1 and its UVs are texels
    layer.addChild(brushNode({{0, 0, 0}, {128, 128, 128}}, "e1u1/metal1_1"));
    const auto scene = buildPathTraceScene(world);
    CHECK(scene.facesWithoutTextureSize == 6);
    for (const auto& v : scene.vertices)
    {
      CHECK(std::abs(v.uv[0]) <= 2.0f);
      CHECK(std::abs(v.uv[1]) <= 2.0f);
    }
  }

  SECTION("surface flags and values make distinct materials")
  {
    auto brush = cuboid({{0, 0, 0}, {64, 64, 64}}, "e1u1/baselt_2");
    auto attributes = SurfaceAttributes{};
    attributes.flags = 0x1;
    attributes.value = 800.0f;
    brush.faces()[0].setSurfaceAttributes(attributes);
    layer.addChild(std::make_unique<BrushNode>(std::move(brush)));

    const auto scene = buildPathTraceScene(world);
    REQUIRE(scene.materials.size() == 2);
    const auto lit = scene.materials[0].surfaceFlags == 0x1 ? 0 : 1;
    CHECK(scene.materials[lit].surfaceFlags == 0x1);
    CHECK(scene.materials[lit].lightValue == 800);
    CHECK(scene.materials[1 - lit].surfaceFlags == 0);
    CHECK(scene.materials[1 - lit].lightValue == 0);
    // one face lit: 2 of the 12 triangles
    CHECK(std::ranges::count(scene.materialIndices, uint32_t(lit)) == 2);
  }

  SECTION("faces the game does not draw are left out")
  {
    auto brush = cuboid({{0, 0, 0}, {64, 64, 64}}, "e1u1/metal1_1");
    auto nodraw = SurfaceAttributes{};
    nodraw.flags = 0x80;
    brush.faces()[0].setSurfaceAttributes(nodraw);
    layer.addChild(std::make_unique<BrushNode>(std::move(brush)));
    layer.addChild(brushNode({{100, 0, 0}, {164, 64, 64}}, "e1u1/clip"));
    layer.addChild(brushNode({{200, 0, 0}, {264, 64, 64}}, "common/trigger"));

    auto trigger = std::make_unique<EntityNode>(Entity{{{"classname", "trigger_once"}}});
    trigger->addChild(brushNode({{300, 0, 0}, {364, 64, 64}}, "e1u1/metal1_1"));
    layer.addChild(std::move(trigger));

    const auto scene = buildPathTraceScene(world);
    CHECK(scene.triangleCount() == 10);
  }

  SECTION("fog_volume entities become fog boxes, not geometry")
  {
    auto fog = std::make_unique<EntityNode>(Entity{{
      {"classname", "fog_volume"},
      {"color", "0.2 0.3 0.4"},
      {"half_extinction", "128"},
      {"softface", "6"},
    }});
    fog->addChild(brushNode({{0, 0, 0}, {64, 64, 32}}, "e1u1/metal1_1"));
    fog->addChild(brushNode({{64, 0, 0}, {128, 64, 64}}, "e1u1/metal1_1"));
    layer.addChild(std::move(fog));

    const auto scene = buildPathTraceScene(world);
    CHECK(scene.triangleCount() == 0);
    REQUIRE(scene.fogVolumes.size() == 1);
    const auto& volume = scene.fogVolumes[0];
    CHECK(volume.mins == vm::vec3f{0, 0, 0});
    CHECK(volume.maxs == vm::vec3f{128, 64, 64});
    CHECK(volume.color == vm::vec3f{0.2f, 0.3f, 0.4f});
    CHECK(volume.halfExtinction == 128.0f);
    CHECK(volume.softface == 6);
  }

  SECTION("N&C lights")
  {
    using Kind = PathTraceScene::Light::Kind;
    layer.addChild(std::make_unique<EntityNode>(Entity{{
      {"classname", "light"},
      {"origin", "10 20 30"},
      {"light", "300"},
    }}));  // a plain light: not one of ours
    layer.addChild(std::make_unique<EntityNode>(Entity{{
      {"classname", "light"},
      {"origin", "-166 -488 234"},
      {"_color", "0.5 0.5 0.5"},
      {"_naclighttype", "0"},
      {"_naclightpow", "4"},
      {"_naclightmax", "5"},
    }}));
    layer.addChild(std::make_unique<EntityNode>(Entity{{
      {"classname", "light"},
      {"origin", "0 0 100"},
      {"_color", "8000 0 0"},
      {"_naclighttype", "1"},
      {"_nacdirection", "1 0 0"},
      {"_nacumbraangle", "30"},
      {"_nacpenumbraangle", "40"},
    }}));
    layer.addChild(std::make_unique<EntityNode>(Entity{{
      {"classname", "light"},
      {"origin", "0 0 100"},
      {"_naclighttype", "2"},
      {"target", "look"},
    }}));
    layer.addChild(std::make_unique<EntityNode>(Entity{{
      {"classname", "target_lighttracker"},
      {"targetname", "look"},
      {"origin", "0 50 100"},
    }}));

    const auto scene = buildPathTraceScene(world);
    REQUIRE(scene.lights.size() == 3);

    const auto& sphere = scene.lights[0];
    CHECK(sphere.kind == Kind::Sphere);
    CHECK(sphere.origin == vm::vec3f{-166, -488, 234});
    CHECK(sphere.color == vm::vec3f{2, 2, 2});
    CHECK(sphere.maxDistance == 5.0f);
    CHECK(sphere.style.pattern.empty());

    const auto& spot = scene.lights[1];
    CHECK(spot.kind == Kind::Spot);
    CHECK(spot.color == vm::vec3f{8000, 0, 0});  // not clamped
    CHECK(spot.direction == vm::vec3f{-1, 0, 0});  // "Forward = 1 0 0" travels along -x
    CHECK(spot.maxDistance == 100.0f);
    CHECK(spot.umbraAngle == 30.0f);
    CHECK(spot.penumbraAngle == 30.0f);  // never wider than the umbra

    const auto& directional = scene.lights[2];
    CHECK(directional.kind == Kind::Directional);
    CHECK(directional.direction == vm::vec3f{0, 1, 0});  // at the tracker
  }

  SECTION("_nacdirection Down = 0 0 1 travels down")
  {
    layer.addChild(std::make_unique<EntityNode>(Entity{{
      {"classname", "light"},
      {"_naclighttype", "1"},
      {"_nacdirection", "0 0 1"},
    }}));
    const auto scene = buildPathTraceScene(world);
    REQUIRE(scene.lights.size() == 1);
    CHECK(scene.lights[0].direction == vm::vec3f{0, 0, -1});
  }

  SECTION("light styles")
  {
    layer.addChild(std::make_unique<EntityNode>(Entity{{
      {"classname", "light"},
      {"_naclighttype", "0"},
      {"style", "9"},
    }}));
    layer.addChild(std::make_unique<EntityNode>(Entity{{
      {"classname", "light"},
      {"_naclighttype", "0"},
      {"style", "9"},
      {"_nacCustom", "az"},
      {"_nacCustomEnabled", "1"},
      {"_nacHz", "10"},
    }}));
    const auto scene = buildPathTraceScene(world);
    REQUIRE(scene.lights.size() == 2);
    CHECK(scene.lights[0].style.pattern == builtInLightStyle(9));
    CHECK(scene.lights[1].style.pattern == "az");
    CHECK(scene.lights[1].style.hz == 10.0f);
  }

  SECTION("light style power")
  {
    auto style = PathTraceScene::LightStyle{};
    CHECK(style.power(12.3) == 1.0f);

    style.pattern = "amz";
    style.hz = 10.0f;
    CHECK(style.power(0.0) == 0.0f);
    CHECK(style.power(0.15) == 12.0f / 25.0f);  // 'm', about half: "power 10, m is 5"
    CHECK(style.power(0.25) == 1.0f);
    CHECK(style.power(0.35) == 0.0f);  // loops

    style.loop = false;
    CHECK(style.power(5.0) == 1.0f);  // holds the last frame

    style.loop = true;
    style.pingPong = true;  // a m z m a m z ...
    CHECK(style.power(0.35) == 12.0f / 25.0f);
    CHECK(style.power(0.45) == 0.0f);

    style.hz = 0.0f;
    CHECK(style.power(3.0) == 0.0f);  // holds the first frame
  }

  SECTION("brush entities other than triggers are geometry")
  {
    auto door = std::make_unique<EntityNode>(Entity{{{"classname", "func_door"}}});
    door->addChild(brushNode({{0, 0, 0}, {64, 8, 96}}, "e1u1/metal1_1"));
    layer.addChild(std::move(door));
    CHECK(buildPathTraceScene(world).triangleCount() == 12);
  }
}

} // namespace tb::mdl
