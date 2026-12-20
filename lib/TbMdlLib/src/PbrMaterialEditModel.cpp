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

#include "mdl/PbrMaterialEditModel.h"

#include "fs/DiskIO.h"
#include "fs/File.h"
#include "fs/FileSystem.h"
#include "fs/PathInfo.h"
#include "fs/PathMatcher.h"
#include "fs/Reader.h"
#include "fs/TraversalMode.h"

#include "kd/filesystem_utils.h"
#include "kd/string_compare.h"

#include <fmt/format.h>

#include <algorithm>
#include <ranges>

namespace tb::mdl
{
namespace
{

const PbrMaterialFile* lastDefinition(
  const std::vector<PbrMaterialFile>& files, const std::string_view materialName)
{
  const auto it = std::ranges::find_if(
    files | std::views::reverse,
    [&](const auto& file) { return file.hasMaterial(materialName); });
  return it != std::ranges::rend(files) ? &*it : nullptr;
}

std::optional<std::string> findImage(
  const std::string& pathWithoutExtension,
  const PbrMaterialEditModel::FileExists& fileExists)
{
  for (const auto* extension : {".tga", ".png"})
  {
    auto path = pathWithoutExtension + extension;
    if (fileExists(path))
    {
      return path;
    }
  }
  return std::nullopt;
}

} // namespace

PbrMaterialEditModel::PbrMaterialEditModel(
  std::string textureName,
  const std::vector<PbrMaterialFile>& gameFiles,
  std::filesystem::path modFilePath,
  PbrMaterialFile modFile,
  const FileExists& fileExists,
  const int emissiveThreshold)
  : m_textureName{std::move(textureName)}
  , m_materialName{materialName(m_textureName)}
  , m_modFilePath{std::move(modFilePath)}
  , m_modFile{std::move(modFile)}
  , m_emissiveThreshold{emissiveThreshold}
{
  if (m_modFile.hasMaterial(m_materialName))
  {
    m_origin = Origin::ModFile;
    m_attributes = m_modFile.attributes(m_materialName);
  }
  else if (const auto* gameFile = lastDefinition(gameFiles, m_materialName))
  {
    m_origin = Origin::GameFile;
    m_attributes = gameFile->attributes(m_materialName);
  }
  else
  {
    m_origin = Origin::New;
    m_attributes = newMaterialAttributes(m_textureName, fileExists);
  }
}

std::string PbrMaterialEditModel::materialName(const std::string_view textureName)
{
  return "textures/" + std::string{textureName};
}

std::string PbrMaterialEditModel::defaultValue(
  const std::string_view key, const int emissiveThreshold)
{
  // as in Q2RTX src/refresh/vkpt/material.c, MAT_Reset
  if (key == "kind")
  {
    return "REGULAR";
  }
  if (key == "emissive_threshold")
  {
    return std::to_string(emissiveThreshold);
  }
  if (key == "roughness_override")
  {
    return "-1";
  }
  if (
    key == "bump_scale" || key == "metalness_factor" || key == "emissive_factor"
    || key == "specular_factor" || key == "base_factor" || key == "light_styles"
    || key == "bsp_radiance" || key == "default_radiance")
  {
    return "1";
  }

  const auto info = PbrMaterialFile::attributeInfo(key);
  if (info && info->type == PbrMaterialFile::AttributeType::Image)
  {
    return "";
  }
  return "0";
}

PbrMaterialFile::Attributes PbrMaterialEditModel::newMaterialAttributes(
  const std::string_view textureName, const FileExists& fileExists)
{
  const auto base = materialName(textureName);

  auto attributes = PbrMaterialFile::Attributes{};
  if (auto path = findImage(base, fileExists))
  {
    attributes.emplace_back("texture_base", std::move(*path));
  }

  auto normals = findImage(base + "_n", fileExists);
  if (normals)
  {
    attributes.emplace_back("texture_normals", std::move(*normals));
  }

  if (auto path = findImage(base + "_light", fileExists))
  {
    attributes.emplace_back("texture_emissive", std::move(*path));
  }

  if (!normals)
  {
    attributes.emplace_back("specular_factor", "0");
    attributes.emplace_back("metalness_factor", "0");
  }

  return attributes;
}

std::filesystem::path PbrMaterialEditModel::modMaterialFilePath(
  const std::filesystem::path& gamePath, const std::string_view mod)
{
  const auto modName = mod.empty() ? std::string_view{"baseq2"} : mod;
  const auto fileName = kdl::ci::str_is_equal(modName, "baseq2")
                          ? std::string{"trenchbroom.mat"}
                          : std::string{modName} + ".mat";
  return gamePath / std::string{modName} / "materials" / fileName;
}

bool PbrMaterialEditModel::isWritableMaterialFile(const std::filesystem::path& path)
{
  return !path.filename().empty()
         && !kdl::ci::str_is_equal(path.filename().string(), "baseq2.mat");
}

std::vector<PbrMaterialFile> PbrMaterialEditModel::loadGameMaterialFiles(
  const fs::FileSystem& fileSystem, const std::filesystem::path& excludedFileName)
{
  if (fileSystem.pathInfo("materials") != fs::PathInfo::Directory)
  {
    return {};
  }

  const auto matcher = fs::makeExtensionPathMatcher({".mat"});
  auto paths = fileSystem.find("materials", fs::TraversalMode::Flat, matcher)
               | kdl::value_or(std::vector<std::filesystem::path>{});

  std::ranges::sort(paths, [](const auto& lhs, const auto& rhs) {
    return lhs.filename().string() < rhs.filename().string();
  });

  auto result = std::vector<PbrMaterialFile>{};
  for (const auto& path : paths)
  {
    if (kdl::ci::str_is_equal(
          path.filename().string(), excludedFileName.filename().string()))
    {
      continue;
    }

    fileSystem.openFile(path) | kdl::transform([&](const auto& file) {
      const auto buffer = file->reader().buffer();
      result.emplace_back(buffer.stringView());
    }) | kdl::transform_error([](const auto&) {
      // skip files that cannot be read
    });
  }
  return result;
}

Result<PbrMaterialFile> PbrMaterialEditModel::loadMaterialFileFromDisk(
  const std::filesystem::path& path)
{
  if (fs::Disk::pathInfo(path) != fs::PathInfo::File)
  {
    return PbrMaterialFile{};
  }

  return kdl::read_file(path)
         | kdl::transform([](const auto& text) { return PbrMaterialFile{text}; })
         | kdl::or_else([](const auto& e) -> Result<PbrMaterialFile> {
             return Error{e.msg};
           });
}

const std::string& PbrMaterialEditModel::textureName() const
{
  return m_textureName;
}

const std::string& PbrMaterialEditModel::materialName() const
{
  return m_materialName;
}

const std::filesystem::path& PbrMaterialEditModel::modFilePath() const
{
  return m_modFilePath;
}

int PbrMaterialEditModel::emissiveThreshold() const
{
  return m_emissiveThreshold;
}

PbrMaterialEditModel::Origin PbrMaterialEditModel::origin() const
{
  return m_origin;
}

const PbrMaterialFile::Attributes& PbrMaterialEditModel::attributes() const
{
  return m_attributes;
}

std::optional<std::string> PbrMaterialEditModel::value(const std::string_view key) const
{
  const auto it = std::ranges::find_if(
    m_attributes, [&](const auto& attribute) { return attribute.first == key; });
  return it != m_attributes.end() ? std::optional{it->second} : std::nullopt;
}

std::string PbrMaterialEditModel::effectiveValue(const std::string_view key) const
{
  return value(key).value_or(defaultValue(key, m_emissiveThreshold));
}

void PbrMaterialEditModel::setAttribute(
  const std::string_view key, const std::string_view value)
{
  ensureModEntry();
  m_modFile.setAttribute(m_materialName, key, value);
  m_attributes = m_modFile.attributes(m_materialName);
  m_modified = true;
}

bool PbrMaterialEditModel::removeAttribute(const std::string_view key)
{
  ensureModEntry();
  if (m_modFile.removeAttribute(m_materialName, key))
  {
    m_attributes = m_modFile.attributes(m_materialName);
    m_modified = true;
    return true;
  }
  return false;
}

void PbrMaterialEditModel::ensureModEntry()
{
  if (m_origin == Origin::ModFile)
  {
    return;
  }

  m_modFile.addMaterial(m_materialName);
  for (const auto& [key, value] : m_attributes)
  {
    m_modFile.setAttribute(m_materialName, key, value);
  }
  m_origin = Origin::ModFile;
  m_modified = true;
}

bool PbrMaterialEditModel::modified() const
{
  return m_modified;
}

const PbrMaterialFile& PbrMaterialEditModel::modFile() const
{
  return m_modFile;
}

Result<void> PbrMaterialEditModel::save()
{
  if (!isWritableMaterialFile(m_modFilePath))
  {
    return Error{fmt::format("Refusing to write '{}'", m_modFilePath.string())};
  }

  ensureModEntry();

  return fs::Disk::createDirectory(m_modFilePath.parent_path())
         | kdl::and_then([&](const auto&) {
             return kdl::with_ostream(
               m_modFilePath,
               std::ios::out | std::ios::binary,
               [&](auto& stream) { stream << m_modFile.toString(); });
           })
         | kdl::transform([&]() { m_modified = false; });
}

} // namespace tb::mdl
