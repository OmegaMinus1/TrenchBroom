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

#include "mdl/PbrMaterialFile.h"

#include <catch2/catch_test_macros.hpp>

namespace tb::mdl
{
namespace
{
using Attributes = PbrMaterialFile::Attributes;

constexpr auto Sample = R"(# materials for e1u1
textures/e1u1/floor3_1:
	texture_base textures/e1u1/floor3_1.tga   # the diffuse
	specular_factor 0.4

textures/e1u1/metal1_1,
textures/e1u1/metal1_2:
	kind CHROME
	bump_scale 2
)";
} // namespace

TEST_CASE("PbrMaterialFile")
{
  SECTION("reads entries and groups")
  {
    const auto file = PbrMaterialFile{Sample};
    CHECK(file.warnings().empty());
    CHECK(
      file.materialNames()
      == std::vector<std::string>{
        "textures/e1u1/floor3_1", "textures/e1u1/metal1_1", "textures/e1u1/metal1_2"});
    CHECK(
      file.attributes("textures/e1u1/floor3_1")
      == Attributes{
        {"texture_base", "textures/e1u1/floor3_1.tga"}, {"specular_factor", "0.4"}});
    CHECK(file.attribute("TEXTURES/E1U1/METAL1_2", "kind") == "CHROME");
    CHECK(file.attribute("textures/e1u1/metal1_1", "bump_scale") == "2");
    CHECK(file.attributes("textures/nope").empty());
  }

  SECTION("writes an unchanged file back byte for byte")
  {
    CHECK(PbrMaterialFile{Sample}.toString() == Sample);
    CHECK(PbrMaterialFile{"a:\r\n\tkind GLASS\r\n"}.toString() == "a:\r\n\tkind GLASS\r\n");
    CHECK(PbrMaterialFile{"a:\n\tkind GLASS"}.toString() == "a:\n\tkind GLASS");
  }

  SECTION("changes a value in place, keeping the comment")
  {
    auto file = PbrMaterialFile{Sample};
    file.setAttribute("textures/e1u1/floor3_1", "texture_base", "x/y.png");
    CHECK(
      file.toString()
      == R"(# materials for e1u1
textures/e1u1/floor3_1:
	texture_base x/y.png   # the diffuse
	specular_factor 0.4

textures/e1u1/metal1_1,
textures/e1u1/metal1_2:
	kind CHROME
	bump_scale 2
)");
  }

  SECTION("adds an attribute after the entry's last one")
  {
    auto file = PbrMaterialFile{Sample};
    file.setAttribute("textures/e1u1/floor3_1", "roughness_override", "0.2");
    CHECK(file.attribute("textures/e1u1/floor3_1", "roughness_override") == "0.2");
    CHECK(
      file.toString().find("\tspecular_factor 0.4\n\troughness_override 0.2\n\n")
      != std::string::npos);
    CHECK(PbrMaterialFile{file.toString()}.warnings().empty());
  }

  SECTION("adds a new material at the end")
  {
    auto file = PbrMaterialFile{Sample};
    file.setAttribute("textures/mymod/glass", "kind", "GLASS");
    CHECK(file.toString().ends_with("\tbump_scale 2\n\ntextures/mymod/glass:\n\tkind GLASS\n"));

    auto empty = PbrMaterialFile{};
    empty.setAttribute("a", "kind", "LAVA");
    CHECK(empty.toString() == "a:\n\tkind LAVA\n");
  }

  SECTION("gives a material in a group its own entry before changing it")
  {
    auto file = PbrMaterialFile{Sample};
    file.setAttribute("textures/e1u1/metal1_2", "kind", "WATER");
    CHECK(file.attribute("textures/e1u1/metal1_2", "kind") == "WATER");
    CHECK(file.attribute("textures/e1u1/metal1_2", "bump_scale") == "2");
    CHECK(file.attribute("textures/e1u1/metal1_1", "kind") == "CHROME");

    const auto reread = PbrMaterialFile{file.toString()};
    CHECK(reread.warnings().empty());
    CHECK(reread.attribute("textures/e1u1/metal1_1", "kind") == "CHROME");
    CHECK(reread.attribute("textures/e1u1/metal1_2", "kind") == "WATER");
    CHECK(file.toString().find("textures/e1u1/metal1_1:\n\tkind CHROME") != std::string::npos);
  }

  SECTION("removes an attribute")
  {
    auto file = PbrMaterialFile{Sample};
    CHECK(file.removeAttribute("textures/e1u1/floor3_1", "specular_factor"));
    CHECK_FALSE(file.removeAttribute("textures/e1u1/floor3_1", "specular_factor"));
    CHECK(!file.attribute("textures/e1u1/floor3_1", "specular_factor"));
    CHECK(file.toString().find("specular") == std::string::npos);
  }

  SECTION("warns as Q2RTX does")
  {
    const auto file = PbrMaterialFile{R"(kind CHROME
a:
	no_such_key 1
	kind
	kind GLASS extra
b,
	kind LAVA
)"};
    REQUIRE(file.warnings().size() == 5);
    CHECK(file.warnings()[0].line == 1);
    CHECK(file.warnings()[1].message == "unknown material attribute 'no_such_key'");
    CHECK(file.warnings()[2].line == 4);
    CHECK(file.warnings()[3].line == 5);
    CHECK(file.warnings()[4].line == 7);
    CHECK(file.materialNames() == std::vector<std::string>{"a"});
  }

  SECTION("the last definition wins")
  {
    const auto file = PbrMaterialFile{"a:\n\tkind GLASS\na:\n\tkind LAVA\n"};
    CHECK(file.attribute("a", "kind") == "LAVA");
  }

  SECTION("knows Q2RTX's attributes and kinds")
  {
    CHECK(PbrMaterialFile::knownAttributes().size() == 17);
    CHECK(PbrMaterialFile::attributeInfo("bump_scale")->type == PbrMaterialFile::AttributeType::Float);
    CHECK(!PbrMaterialFile::attributeInfo("nope"));
    CHECK(PbrMaterialFile::kinds().size() == 10);
  }
}

} // namespace tb::mdl
