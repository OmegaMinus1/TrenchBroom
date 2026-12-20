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

#include "gl/Vertex.h"
#include "mdl/Brush.h"
#include "mdl/BrushFace.h"
#include "mdl/BrushFaceHandle.h"
#include "mdl/BrushNode.h"
#include "mdl/BrushRendererBrushCache.h"
#include "mdl/CatchConfig.h"
#include "mdl/Map.h"
#include "mdl/MapFixture.h"
#include "mdl/Map_Brushes.h"
#include "mdl/Map_Nodes.h"
#include "mdl/Map_Selection.h"
#include "mdl/TagAttribute.h"
#include "mdl/TagMatcher.h"
#include "mdl/TestFactory.h"
#include "mdl/UpdateBrushFaceAttributes.h"

#include <vector>

#include <catch2/catch_test_macros.hpp>

namespace tb::mdl
{
namespace
{

/**
 * Returns the third UV component of each face's vertices, by face index.
 */
std::vector<std::vector<float>> emissiveComponentsByFace(const BrushNode& brushNode)
{
  auto& cache = brushNode.brushRendererBrushCache();
  cache.validateVertexCache(brushNode);

  const auto& faces = brushNode.brush().faces();
  auto result = std::vector<std::vector<float>>(faces.size());
  for (const auto& cachedFace : cache.cachedFacesSortedByMaterial())
  {
    const auto faceIndex = static_cast<size_t>(cachedFace.face - faces.data());
    for (size_t i = 0; i < cachedFace.vertexCount; ++i)
    {
      const auto& vertex =
        cache.cachedVertices()[cachedFace.indexOfFirstVertexRelativeToBrush + i];
      result[faceIndex].push_back(gl::getVertexComponent<2>(vertex).z());
    }
  }
  return result;
}

} // namespace

TEST_CASE("BrushRendererBrushCache")
{
  auto fixtureConfig = MapFixtureConfig{};
  fixtureConfig.gameInfo.gameConfig.smartTags = {
    SmartTag{
      "Light",
      {TagAttributes::Emissive},
      std::make_unique<SurfaceFlagsTagMatcher>(1),
    },
    SmartTag{
      "Slick",
      {},
      std::make_unique<SurfaceFlagsTagMatcher>(2),
    },
  };

  auto fixture = MapFixture{};
  auto& map = fixture.create(fixtureConfig);

  SECTION("isEmissive")
  {
    auto* brushNode =
      addNode(map, parentForNodes(map), createBrushNode(map, "light", [](auto& b) {
                b.face(0).setSurfaceAttributes({.flags = 1});
                b.face(1).setSurfaceAttributes({.flags = 2});
                b.face(2).setSurfaceAttributes({.flags = 3});
              }));

    const auto& faces = brushNode->brush().faces();
    CHECK(isEmissive(faces[0]));
    CHECK(!isEmissive(faces[1]));
    CHECK(isEmissive(faces[2]));
    for (size_t i = 3; i < faces.size(); ++i)
    {
      CHECK(!isEmissive(faces[i]));
    }
  }

  SECTION("validateVertexCache marks the vertices of emissive faces")
  {
    auto* brushNode =
      addNode(map, parentForNodes(map), createBrushNode(map, "light", [](auto& b) {
                b.face(0).setSurfaceAttributes({.flags = 1});
              }));

    const auto components = emissiveComponentsByFace(*brushNode);
    REQUIRE(components.size() == brushNode->brush().faceCount());
    for (size_t i = 0; i < components.size(); ++i)
    {
      CAPTURE(i);
      REQUIRE(!components[i].empty());
      for (const auto component : components[i])
      {
        CHECK(component == (i == 0 ? 1.0f : 0.0f));
      }
    }
  }

  SECTION("Setting the light flag updates the cached vertices")
  {
    auto* brushNode = addNode(map, parentForNodes(map), createBrushNode(map, "light"));
    REQUIRE(emissiveComponentsByFace(*brushNode)[1] == std::vector<float>(4, 0.0f));

    selectBrushFaces(map, {BrushFaceHandle{*brushNode, 1u}});
    setBrushFaceAttributes(map, {.surfaceFlags = SetFlagBits{1}});
    deselectAll(map);

    const auto components = emissiveComponentsByFace(*brushNode);
    CHECK(components[0] == std::vector<float>(4, 0.0f));
    CHECK(components[1] == std::vector<float>(4, 1.0f));
  }
}

} // namespace tb::mdl
