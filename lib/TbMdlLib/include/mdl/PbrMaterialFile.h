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

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tb::mdl
{

/**
 * Q2RTX's PBR material definitions (.mat files under materials/), for the material editor.
 *
 * The format, as Q2RTX's own parser reads it:
 *
 *   # a comment
 *   textures/e1u1/floor3_1:
 *       texture_base textures/e1u1/floor3_1.tga
 *       specular_factor 0.4
 *
 *   textures/e1u1/metal1_1,
 *   textures/e1u1/metal1_2:
 *       kind CHROME
 *
 * A line ending in ',' adds a name to a group, a line ending in ':' ends the names; the
 * "key value" lines after it apply to every name in the group.
 *
 * The file keeps its text: unchanged parts are written back byte for byte, and an edit
 * changes as little as it can (a value in place, a new line after the entry's last
 * attribute), so comments, order and indentation survive.
 */
class PbrMaterialFile
{
public:
  enum class AttributeType
  {
    Float,
    Int,
    Bool,
    Image,
    Kind,
  };

  struct AttributeInfo
  {
    std::string_view name;
    AttributeType type;
  };

  /** The attributes Q2RTX knows, in the order an editor shows them. */
  static const std::vector<AttributeInfo>& knownAttributes();

  /** The values of the "kind" attribute. */
  static const std::vector<std::string_view>& kinds();

  static std::optional<AttributeInfo> attributeInfo(std::string_view name);

  struct Warning
  {
    size_t line; // 1-based
    std::string message;
  };

  using Attributes = std::vector<std::pair<std::string, std::string>>;

private:
  struct Entry
  {
    std::vector<std::string> names;
    std::vector<size_t> nameLines; // index into m_lines, one per name
    std::vector<size_t> attributeLines;
  };

  std::vector<std::string> m_lines;
  bool m_endsWithNewline = true;
  std::vector<Entry> m_entries;
  std::vector<Warning> m_warnings;

public:
  PbrMaterialFile();
  explicit PbrMaterialFile(std::string_view text);

  /** Problems found while reading, as Q2RTX would report them; reading never fails. */
  const std::vector<Warning>& warnings() const;

  /** Every material name defined, in file order. */
  std::vector<std::string> materialNames() const;

  bool hasMaterial(std::string_view name) const;

  /** The attributes that apply to the material, in file order; a key given twice keeps
   * the last value, as in Q2RTX. Empty if the material is not defined. */
  Attributes attributes(std::string_view name) const;

  std::optional<std::string> attribute(std::string_view name, std::string_view key) const;

  /** Adds an entry with no attributes at the end. Does nothing if it is defined. */
  void addMaterial(std::string_view name);

  /**
   * Sets an attribute, adding the material if needed. If the material shares its entry
   * with others, it first gets an entry of its own (a copy of the shared attributes), so
   * the others are unchanged.
   */
  void setAttribute(std::string_view name, std::string_view key, std::string_view value);

  /** Removes every line that sets the key for this material (splitting a shared entry
   * first). Returns whether anything was removed. */
  bool removeAttribute(std::string_view name, std::string_view key);

  std::string toString() const;

private:
  void parse();
  Entry* findEntry(std::string_view name);
  const Entry* findEntry(std::string_view name) const;
  Entry& ownEntry(std::string_view name);
  void insertLine(size_t index, std::string line);
  void eraseLine(size_t index);
  std::string indentation() const;
};

} // namespace tb::mdl
