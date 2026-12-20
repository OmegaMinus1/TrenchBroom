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

#include "base/Result.h"
#include "mdl/PbrMaterialFile.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tb::fs
{
class FileSystem;
}

namespace tb::mdl
{

/**
 * The state behind the PBR material editor, without any widgets: one Q2RTX material,
 * looked up by its Quake 2 texture name, in the game's .mat files and in the mod's own
 * .mat file, which is the only one that is ever written.
 *
 * Q2RTX loads every .mat file in materials/. Where several define the same material, the
 * whole entry of the last one wins (Q2RTX sorts them by file name), so a mod's entry
 * replaces the game's entry rather than adding to it. This model follows that: the values
 * it shows are those of the last definition, and the first edit copies that definition
 * into the mod file, so that the mod's entry starts out the same.
 */
class PbrMaterialEditModel
{
public:
  /** Q2RTX's default for pt_surface_lights_threshold, the default emissive_threshold. */
  static constexpr int DefaultEmissiveThreshold = 215;

  /** Whether a file exists in the game file system, given its path relative to it. */
  using FileExists = std::function<bool(const std::filesystem::path&)>;

  /** Where the values shown come from. */
  enum class Origin
  {
    /** The mod's own file defines the material. */
    ModFile,
    /** Only one of the game's other files defines it. */
    GameFile,
    /** No file defines it; the values are a new entry built from the images found. */
    New,
  };

private:
  std::string m_textureName;
  std::string m_materialName;
  std::filesystem::path m_modFilePath;
  PbrMaterialFile m_modFile;
  int m_emissiveThreshold;
  Origin m_origin;
  PbrMaterialFile::Attributes m_attributes;
  bool m_modified = false;

public:
  /**
   * @param textureName the Quake 2 texture name, e.g. "e1u1/metal1_1"
   * @param gameFiles the game's .mat files other than the mod file, in load order:
   * later files override earlier ones
   * @param modFilePath the mod's own .mat file, written by save()
   * @param modFile the current contents of the mod file (empty if it does not exist)
   * @param fileExists used to find the images of a new entry
   * @param emissiveThreshold the game's pt_surface_lights_threshold
   */
  PbrMaterialEditModel(
    std::string textureName,
    const std::vector<PbrMaterialFile>& gameFiles,
    std::filesystem::path modFilePath,
    PbrMaterialFile modFile,
    const FileExists& fileExists,
    int emissiveThreshold = DefaultEmissiveThreshold);

  /** The .mat entry name of a Quake 2 texture: "textures/" + the texture name. */
  static std::string materialName(std::string_view textureName);

  /** The value Q2RTX uses when a material does not set the attribute. */
  static std::string defaultValue(
    std::string_view key, int emissiveThreshold = DefaultEmissiveThreshold);

  /**
   * The attributes of a new entry for a texture that no .mat file defines, from the
   * images present in the game file system, named as in Q2RTX's baseq2.mat:
   * textures/<name>.tga (or .png) as texture_base, textures/<name>_n.tga as
   * texture_normals and textures/<name>_light.tga as texture_emissive.
   *
   * Without a normal map, specular_factor and metalness_factor are 0, which is what
   * Q2RTX does for a texture with no entry, so the new entry looks the same in game.
   */
  static PbrMaterialFile::Attributes newMaterialAttributes(
    std::string_view textureName, const FileExists& fileExists);

  /**
   * The mod's own .mat file: <game path>/<mod>/materials/<mod>.mat. For the base game,
   * whose baseq2.mat must never be written, <game path>/baseq2/materials/trenchbroom.mat.
   *
   * Note that Q2RTX picks the definition from the file whose name sorts last, so a mod
   * whose name sorts before "baseq2" does not override baseq2.mat entries.
   */
  static std::filesystem::path modMaterialFilePath(
    const std::filesystem::path& gamePath, std::string_view mod);

  /** False for Q2RTX's own baseq2.mat, which the editor never writes. */
  static bool isWritableMaterialFile(const std::filesystem::path& path);

  /**
   * Reads every .mat file in the materials/ folder of the given file system, sorted by
   * file name as Q2RTX loads them, leaving out files with the given name (the mod file,
   * which is read from disk). Files that cannot be read are skipped.
   */
  static std::vector<PbrMaterialFile> loadGameMaterialFiles(
    const fs::FileSystem& fileSystem, const std::filesystem::path& excludedFileName);

  /** Reads a .mat file from disk; an empty file if it does not exist. */
  static Result<PbrMaterialFile> loadMaterialFileFromDisk(
    const std::filesystem::path& path);

  const std::string& textureName() const;
  const std::string& materialName() const;
  const std::filesystem::path& modFilePath() const;
  int emissiveThreshold() const;

  /** Where the values come from: the mod file once it has been edited. */
  Origin origin() const;

  /** The attributes the material sets, in file order. */
  const PbrMaterialFile::Attributes& attributes() const;

  /** The value the material sets, or nullopt if it uses the default. */
  std::optional<std::string> value(std::string_view key) const;

  /** The value the material sets, or else the default. */
  std::string effectiveValue(std::string_view key) const;

  /** Sets an attribute in the mod file, starting the mod's entry if needed. */
  void setAttribute(std::string_view key, std::string_view value);

  /**
   * Removes an attribute from the mod file, starting the mod's entry if needed, so the
   * material uses the default. Returns whether the material had set it.
   */
  bool removeAttribute(std::string_view key);

  /** Makes sure the mod file has an entry for the material (with the values shown). */
  void ensureModEntry();

  /** Whether the mod file was changed since it was loaded or last saved. */
  bool modified() const;

  const PbrMaterialFile& modFile() const;

  /**
   * Writes the mod file, with the material's entry, creating its folder if needed.
   * Fails for a file that must not be written (see isWritableMaterialFile).
   */
  Result<void> save();
};

} // namespace tb::mdl
