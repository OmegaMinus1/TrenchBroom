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

#include "fs/DiskFileSystem.h"
#include "fs/TestEnvironment.h"
#include "mdl/CatchConfig.h"
#include "mdl/PbrMaterialEditModel.h"

#include <set>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

namespace tb::mdl
{
namespace
{

using Model = PbrMaterialEditModel;

Model::FileExists filesPresent(std::set<std::filesystem::path> paths)
{
  return [paths = std::move(paths)](const auto& path) { return paths.contains(path); };
}

const auto noFiles = filesPresent({});

using Attributes = PbrMaterialFile::Attributes;

} // namespace

TEST_CASE("PbrMaterialEditModel")
{
  const auto gameFile = PbrMaterialFile{R"(textures/e1u1/metal1_1:
	texture_base textures/e1u1/metal1_1.tga
	texture_normals textures/e1u1/metal1_1_n.tga
	base_factor 2.5

textures/e1u1/floor1_1:
	kind CHROME
)"};

  const auto laterGameFile = PbrMaterialFile{R"(textures/e1u1/floor1_1:
	kind GLASS
	roughness_override 0.2
)"};

  const auto modPath = std::filesystem::path{"/game/mymod/materials/mymod.mat"};

  SECTION("materialName")
  {
    CHECK(Model::materialName("e1u1/metal1_1") == "textures/e1u1/metal1_1");
  }

  SECTION("defaultValue")
  {
    CHECK(Model::defaultValue("kind") == "REGULAR");
    CHECK(Model::defaultValue("bump_scale") == "1");
    CHECK(Model::defaultValue("roughness_override") == "-1");
    CHECK(Model::defaultValue("metalness_factor") == "1");
    CHECK(Model::defaultValue("emissive_factor") == "1");
    CHECK(Model::defaultValue("specular_factor") == "1");
    CHECK(Model::defaultValue("base_factor") == "1");
    CHECK(Model::defaultValue("light_styles") == "1");
    CHECK(Model::defaultValue("bsp_radiance") == "1");
    CHECK(Model::defaultValue("default_radiance") == "1");
    CHECK(Model::defaultValue("emissive_threshold") == "215");
    CHECK(Model::defaultValue("emissive_threshold", 100) == "100");
    CHECK(Model::defaultValue("is_light") == "0");
    CHECK(Model::defaultValue("synth_emissive") == "0");
    CHECK(Model::defaultValue("texture_base") == "");
    CHECK(Model::defaultValue("texture_mask") == "");

    // every known attribute has a default
    for (const auto& info : PbrMaterialFile::knownAttributes())
    {
      CAPTURE(info.name);
      const auto value = Model::defaultValue(info.name);
      CHECK((info.type == PbrMaterialFile::AttributeType::Image || !value.empty()));
    }
  }

  SECTION("newMaterialAttributes")
  {
    SECTION("No images")
    {
      CHECK(
        Model::newMaterialAttributes("e1u1/wall", noFiles)
        == Attributes{{"specular_factor", "0"}, {"metalness_factor", "0"}});
    }

    SECTION("All images")
    {
      const auto fileExists = filesPresent({
        "textures/e1u1/wall.tga",
        "textures/e1u1/wall_n.tga",
        "textures/e1u1/wall_light.tga",
      });
      CHECK(
        Model::newMaterialAttributes("e1u1/wall", fileExists)
        == Attributes{
          {"texture_base", "textures/e1u1/wall.tga"},
          {"texture_normals", "textures/e1u1/wall_n.tga"},
          {"texture_emissive", "textures/e1u1/wall_light.tga"},
        });
    }

    SECTION("PNG images, TGA preferred")
    {
      const auto fileExists = filesPresent({
        "textures/e1u1/wall.png",
        "textures/e1u1/wall_light.png",
        "textures/e1u1/wall_light.tga",
      });
      CHECK(
        Model::newMaterialAttributes("e1u1/wall", fileExists)
        == Attributes{
          {"texture_base", "textures/e1u1/wall.png"},
          {"texture_emissive", "textures/e1u1/wall_light.tga"},
          {"specular_factor", "0"},
          {"metalness_factor", "0"},
        });
    }
  }

  SECTION("modMaterialFilePath")
  {
    CHECK(
      Model::modMaterialFilePath("/q2rtx", "mymod")
      == std::filesystem::path{"/q2rtx/mymod/materials/mymod.mat"});
    CHECK(
      Model::modMaterialFilePath("/q2rtx", "baseq2")
      == std::filesystem::path{"/q2rtx/baseq2/materials/trenchbroom.mat"});
    CHECK(
      Model::modMaterialFilePath("/q2rtx", "")
      == std::filesystem::path{"/q2rtx/baseq2/materials/trenchbroom.mat"});
  }

  SECTION("isWritableMaterialFile")
  {
    CHECK(Model::isWritableMaterialFile("/q2rtx/mymod/materials/mymod.mat"));
    CHECK(!Model::isWritableMaterialFile(
      "/q2rtx/baseq2/materials/baseq2.mat"));
    CHECK(!Model::isWritableMaterialFile("/q2rtx/mod/materials/BaseQ2.MAT"));
    CHECK(!Model::isWritableMaterialFile(""));
  }

  SECTION("Values of a material only the game defines")
  {
    auto model = Model{
      "e1u1/metal1_1", {gameFile, laterGameFile}, modPath, PbrMaterialFile{}, noFiles};

    CHECK(model.materialName() == "textures/e1u1/metal1_1");
    CHECK(model.origin() == Model::Origin::GameFile);
    CHECK(model.value("base_factor") == "2.5");
    CHECK(model.value("kind") == std::nullopt);
    CHECK(model.effectiveValue("kind") == "REGULAR");
    CHECK(model.effectiveValue("base_factor") == "2.5");
    CHECK(!model.modified());
    CHECK(!model.modFile().hasMaterial("textures/e1u1/metal1_1"));
  }

  SECTION("A later file's entry replaces an earlier one")
  {
    auto model = Model{
      "e1u1/floor1_1", {gameFile, laterGameFile}, modPath, PbrMaterialFile{}, noFiles};

    CHECK(
      model.attributes() == Attributes{{"kind", "GLASS"}, {"roughness_override", "0.2"}});
  }

  SECTION("The mod's entry replaces the game's")
  {
    auto model = Model{
      "e1u1/floor1_1",
      {gameFile, laterGameFile},
      modPath,
      PbrMaterialFile{"textures/e1u1/floor1_1:\n\tkind WATER\n"},
      noFiles};

    CHECK(model.origin() == Model::Origin::ModFile);
    CHECK(model.attributes() == Attributes{{"kind", "WATER"}});
  }

  SECTION("A material no file defines starts from the images present")
  {
    auto model = Model{
      "e1u1/new",
      {gameFile},
      modPath,
      PbrMaterialFile{},
      filesPresent({"textures/e1u1/new.tga", "textures/e1u1/new_n.tga"})};

    CHECK(model.origin() == Model::Origin::New);
    CHECK(
      model.attributes()
      == Attributes{
        {"texture_base", "textures/e1u1/new.tga"},
        {"texture_normals", "textures/e1u1/new_n.tga"},
      });
    CHECK(!model.modFile().hasMaterial("textures/e1u1/new"));

    model.ensureModEntry();
    CHECK(model.origin() == Model::Origin::ModFile);
    CHECK(model.modified());
    CHECK(model.modFile().attributes("textures/e1u1/new") == model.attributes());
  }

  SECTION("setAttribute copies the game's entry into the mod file first")
  {
    auto model = Model{
      "e1u1/metal1_1",
      {gameFile},
      modPath,
      PbrMaterialFile{"# my materials\n"},
      noFiles};

    model.setAttribute("kind", "CHROME");
    model.setAttribute("base_factor", "3");

    CHECK(model.origin() == Model::Origin::ModFile);
    CHECK(model.modified());
    CHECK(
      model.attributes()
      == Attributes{
        {"texture_base", "textures/e1u1/metal1_1.tga"},
        {"texture_normals", "textures/e1u1/metal1_1_n.tga"},
        {"base_factor", "3"},
        {"kind", "CHROME"},
      });
    CHECK(model.modFile().attributes("textures/e1u1/metal1_1") == model.attributes());

    // the game's file is unchanged
    CHECK(gameFile.attribute("textures/e1u1/metal1_1", "base_factor") == "2.5");
  }

  SECTION("removeAttribute makes the material use the default")
  {
    auto model = Model{
      "e1u1/metal1_1", {gameFile}, modPath, PbrMaterialFile{}, noFiles};

    CHECK(model.removeAttribute("base_factor"));
    CHECK(model.value("base_factor") == std::nullopt);
    CHECK(model.effectiveValue("base_factor") == "1");
    CHECK(model.modFile().hasMaterial("textures/e1u1/metal1_1"));
    CHECK(
      model.modFile().attribute("textures/e1u1/metal1_1", "base_factor") == std::nullopt);

    CHECK(!model.removeAttribute("base_factor"));
  }

  SECTION("emissiveThreshold")
  {
    auto model = Model{
      "e1u1/metal1_1", {gameFile}, modPath, PbrMaterialFile{}, noFiles, 180};
    CHECK(model.emissiveThreshold() == 180);
    CHECK(model.effectiveValue("emissive_threshold") == "180");
  }

  SECTION("save")
  {
    auto env = fs::TestEnvironment{};

    SECTION("Creates the file and its folder")
    {
      const auto path = env.dir() / "mymod" / "materials" / "mymod.mat";
      auto model = Model{"e1u1/metal1_1", {gameFile}, path, PbrMaterialFile{}, noFiles};
      model.setAttribute("kind", "CHROME");

      CHECK(model.save().is_success());
      CHECK(!model.modified());
      CHECK(
        env.loadFile(path)
        == "textures/e1u1/metal1_1:\n"
           "\ttexture_base textures/e1u1/metal1_1.tga\n"
           "\ttexture_normals textures/e1u1/metal1_1_n.tga\n"
           "\tbase_factor 2.5\n"
           "\tkind CHROME\n");

      CHECK(
        Model::loadMaterialFileFromDisk(path).value().attribute(
          "textures/e1u1/metal1_1", "kind")
        == "CHROME");
    }

    SECTION("Writes a new material's entry without edits")
    {
      const auto path = env.dir() / "mymod" / "materials" / "mymod.mat";
      auto model = Model{"e1u1/wall", {}, path, PbrMaterialFile{}, noFiles};

      CHECK(model.save().is_success());
      CHECK(
        env.loadFile(path)
        == "textures/e1u1/wall:\n\tspecular_factor 0\n\tmetalness_factor 0\n");
    }

    SECTION("Refuses to write baseq2.mat")
    {
      const auto path = env.dir() / "baseq2" / "materials" / "baseq2.mat";
      auto model = Model{"e1u1/metal1_1", {gameFile}, path, PbrMaterialFile{}, noFiles};
      model.setAttribute("kind", "CHROME");

      CHECK(model.save().is_error());
      CHECK(!env.fileExists(path));
    }
  }

  SECTION("loadMaterialFileFromDisk")
  {
    auto env = fs::TestEnvironment{};
    CHECK(
      Model::loadMaterialFileFromDisk(env.dir() / "missing.mat")
        .value()
        .materialNames()
        .empty());
  }

  SECTION("loadGameMaterialFiles")
  {
    auto env = fs::TestEnvironment{[](auto& e) {
      e.createDirectory("materials");
      e.createFile("materials/zz.mat", "textures/a:\n\tkind GLASS\n");
      e.createFile("materials/baseq2.mat", "textures/a:\n\tkind CHROME\n");
      e.createFile("materials/mymod.mat", "textures/a:\n\tkind WATER\n");
      e.createFile("materials/readme.txt", "not a material file");
    }};

    const auto fileSystem = fs::DiskFileSystem{env.dir()};
    const auto files = Model::loadGameMaterialFiles(fileSystem, "mymod.mat");
    REQUIRE(files.size() == 2);
    CHECK(files[0].attribute("textures/a", "kind") == "CHROME");
    CHECK(files[1].attribute("textures/a", "kind") == "GLASS");

    const auto emptyEnv = fs::TestEnvironment{};
    CHECK(Model::loadGameMaterialFiles(
            fs::DiskFileSystem{emptyEnv.dir()}, "mymod.mat")
            .empty());
  }
}

} // namespace tb::mdl
