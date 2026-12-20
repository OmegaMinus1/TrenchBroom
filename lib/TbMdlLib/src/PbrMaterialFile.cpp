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

#include <algorithm>
#include <cctype>

namespace tb::mdl
{
namespace
{

bool isSpace(const char c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/** The part of a line before any comment, without trailing whitespace. */
std::string_view content(std::string_view line)
{
  if (const auto hash = line.find('#'); hash != std::string_view::npos)
  {
    line = line.substr(0, hash);
  }
  while (!line.empty() && isSpace(line.back()))
  {
    line.remove_suffix(1);
  }
  return line;
}

std::string_view trimLeft(std::string_view s)
{
  while (!s.empty() && isSpace(s.front()))
  {
    s.remove_prefix(1);
  }
  return s;
}

bool equalsIgnoreCase(const std::string_view a, const std::string_view b)
{
  return a.size() == b.size()
         && std::equal(a.begin(), a.end(), b.begin(), [](const char x, const char y) {
              return std::tolower(static_cast<unsigned char>(x))
                     == std::tolower(static_cast<unsigned char>(y));
            });
}

struct AttributeLine
{
  size_t keyBegin, keyEnd, valueBegin, valueEnd;
  bool extra; // more than two tokens
};

std::optional<AttributeLine> splitAttributeLine(const std::string_view line)
{
  const auto text = content(line);
  auto pos = size_t{0};
  const auto token = [&]() -> std::optional<std::pair<size_t, size_t>> {
    while (pos < text.size() && isSpace(text[pos]))
    {
      ++pos;
    }
    if (pos == text.size())
    {
      return std::nullopt;
    }
    const auto begin = pos;
    while (pos < text.size() && !isSpace(text[pos]))
    {
      ++pos;
    }
    return std::pair{begin, pos};
  };

  const auto key = token();
  const auto value = token();
  if (!key || !value)
  {
    return std::nullopt;
  }
  const auto extra = token().has_value();
  return AttributeLine{key->first, key->second, value->first, value->second, extra};
}

std::string_view keyOf(const std::string_view line, const AttributeLine& a)
{
  return line.substr(a.keyBegin, a.keyEnd - a.keyBegin);
}

std::string_view valueOf(const std::string_view line, const AttributeLine& a)
{
  return line.substr(a.valueBegin, a.valueEnd - a.valueBegin);
}

} // namespace

const std::vector<PbrMaterialFile::AttributeInfo>& PbrMaterialFile::knownAttributes()
{
  // as in Q2RTX src/refresh/vkpt/material.c, c_Attributes
  static const auto attributes = std::vector<AttributeInfo>{
    {"kind", AttributeType::Kind},
    {"texture_base", AttributeType::Image},
    {"texture_normals", AttributeType::Image},
    {"texture_emissive", AttributeType::Image},
    {"texture_mask", AttributeType::Image},
    {"base_factor", AttributeType::Float},
    {"specular_factor", AttributeType::Float},
    {"metalness_factor", AttributeType::Float},
    {"roughness_override", AttributeType::Float},
    {"bump_scale", AttributeType::Float},
    {"emissive_factor", AttributeType::Float},
    {"is_light", AttributeType::Bool},
    {"light_styles", AttributeType::Bool},
    {"bsp_radiance", AttributeType::Bool},
    {"default_radiance", AttributeType::Float},
    {"synth_emissive", AttributeType::Bool},
    {"emissive_threshold", AttributeType::Int},
  };
  return attributes;
}

const std::vector<std::string_view>& PbrMaterialFile::kinds()
{
  static const auto kinds = std::vector<std::string_view>{
    "REGULAR",
    "CHROME",
    "GLASS",
    "WATER",
    "LAVA",
    "SKY",
    "SLIME",
    "INVISIBLE",
    "SCREEN",
    "CAMERA",
  };
  return kinds;
}

std::optional<PbrMaterialFile::AttributeInfo> PbrMaterialFile::attributeInfo(
  const std::string_view name)
{
  const auto& attributes = knownAttributes();
  const auto it = std::ranges::find_if(
    attributes, [&](const auto& info) { return info.name == name; });
  return it != attributes.end() ? std::optional{*it} : std::nullopt;
}

PbrMaterialFile::PbrMaterialFile() = default;

PbrMaterialFile::PbrMaterialFile(const std::string_view text)
{
  if (!text.empty())
  {
    auto begin = size_t{0};
    while (begin <= text.size())
    {
      const auto end = text.find('\n', begin);
      if (end == std::string_view::npos)
      {
        m_lines.emplace_back(text.substr(begin));
        m_endsWithNewline = false;
        break;
      }
      m_lines.emplace_back(text.substr(begin, end - begin));
      begin = end + 1;
      if (begin == text.size())
      {
        break;
      }
    }
  }
  parse();
}

void PbrMaterialFile::parse()
{
  enum class State
  {
    Initial,
    AccumulatingNames,
    ReadingParams,
  };

  auto state = State::Initial;
  for (size_t i = 0; i < m_lines.size(); ++i)
  {
    const auto text = content(m_lines[i]);
    if (text.empty())
    {
      continue;
    }

    const auto last = text.back();
    if (last == ':' || last == ',')
    {
      auto name = std::string{trimLeft(text.substr(0, text.size() - 1))};
      if (state != State::AccumulatingNames)
      {
        m_entries.emplace_back();
      }
      m_entries.back().names.push_back(std::move(name));
      m_entries.back().nameLines.push_back(i);
      state = last == ',' ? State::AccumulatingNames : State::ReadingParams;
      continue;
    }

    const auto attribute = splitAttributeLine(m_lines[i]);
    if (!attribute)
    {
      m_warnings.push_back({i + 1, "expected key and value"});
      continue;
    }
    if (attribute->extra)
    {
      m_warnings.push_back(
        {i + 1, "unexpected extra characters after the key and value"});
      continue;
    }
    if (state == State::Initial)
    {
      m_warnings.push_back(
        {i + 1, "expected material name section before any parameters"});
      continue;
    }
    if (state == State::AccumulatingNames)
    {
      // Q2RTX drops the whole group
      m_warnings.push_back(
        {i + 1,
         "expected a final material name section ending with a colon before any "
         "parameters"});
      m_entries.pop_back();
      state = State::Initial;
      continue;
    }
    if (!attributeInfo(keyOf(m_lines[i], *attribute)))
    {
      m_warnings.push_back(
        {i + 1,
         "unknown material attribute '" + std::string{keyOf(m_lines[i], *attribute)}
           + "'"});
    }
    m_entries.back().attributeLines.push_back(i);
  }

  if (state == State::AccumulatingNames && !m_entries.empty())
  {
    m_entries.pop_back();
  }
}

const std::vector<PbrMaterialFile::Warning>& PbrMaterialFile::warnings() const
{
  return m_warnings;
}

std::vector<std::string> PbrMaterialFile::materialNames() const
{
  auto names = std::vector<std::string>{};
  for (const auto& entry : m_entries)
  {
    names.insert(names.end(), entry.names.begin(), entry.names.end());
  }
  return names;
}

bool PbrMaterialFile::hasMaterial(const std::string_view name) const
{
  return findEntry(name) != nullptr;
}

const PbrMaterialFile::Entry* PbrMaterialFile::findEntry(const std::string_view name) const
{
  // the last definition wins, as in Q2RTX
  for (auto it = m_entries.rbegin(); it != m_entries.rend(); ++it)
  {
    if (std::ranges::any_of(
          it->names, [&](const auto& n) { return equalsIgnoreCase(n, name); }))
    {
      return &*it;
    }
  }
  return nullptr;
}

PbrMaterialFile::Entry* PbrMaterialFile::findEntry(const std::string_view name)
{
  return const_cast<Entry*>(std::as_const(*this).findEntry(name));
}

PbrMaterialFile::Attributes PbrMaterialFile::attributes(const std::string_view name) const
{
  auto result = Attributes{};
  if (const auto* entry = findEntry(name))
  {
    for (const auto index : entry->attributeLines)
    {
      const auto& line = m_lines[index];
      const auto a = *splitAttributeLine(line);
      const auto key = std::string{keyOf(line, a)};
      const auto value = std::string{valueOf(line, a)};
      if (auto it = std::ranges::find_if(
            result, [&](const auto& kv) { return kv.first == key; });
          it != result.end())
      {
        it->second = value;
      }
      else
      {
        result.emplace_back(key, value);
      }
    }
  }
  return result;
}

std::optional<std::string> PbrMaterialFile::attribute(
  const std::string_view name, const std::string_view key) const
{
  for (const auto& [k, v] : attributes(name))
  {
    if (k == key)
    {
      return v;
    }
  }
  return std::nullopt;
}

void PbrMaterialFile::insertLine(const size_t index, std::string line)
{
  if (!m_lines.empty() && !m_lines.front().empty() && m_lines.front().back() == '\r')
  {
    line += '\r'; // keep CRLF files CRLF
  }
  m_lines.insert(m_lines.begin() + static_cast<std::ptrdiff_t>(index), std::move(line));
  for (auto& entry : m_entries)
  {
    for (auto& i : entry.nameLines)
    {
      i += i >= index ? 1 : 0;
    }
    for (auto& i : entry.attributeLines)
    {
      i += i >= index ? 1 : 0;
    }
  }
}

void PbrMaterialFile::eraseLine(const size_t index)
{
  m_lines.erase(m_lines.begin() + static_cast<std::ptrdiff_t>(index));
  for (auto& entry : m_entries)
  {
    for (auto& i : entry.nameLines)
    {
      i -= i > index ? 1 : 0;
    }
    std::erase(entry.attributeLines, index);
    for (auto& i : entry.attributeLines)
    {
      i -= i > index ? 1 : 0;
    }
  }
}

std::string PbrMaterialFile::indentation() const
{
  for (const auto& entry : m_entries)
  {
    if (!entry.attributeLines.empty())
    {
      const auto& line = m_lines[entry.attributeLines.front()];
      const auto indent = line.size() - trimLeft(line).size();
      return line.substr(0, indent);
    }
  }
  return "\t";
}

void PbrMaterialFile::addMaterial(const std::string_view name)
{
  if (hasMaterial(name))
  {
    return;
  }
  if (!m_lines.empty() && !content(m_lines.back()).empty())
  {
    insertLine(m_lines.size(), "");
  }
  insertLine(m_lines.size(), std::string{name} + ":");
  m_entries.push_back({{std::string{name}}, {m_lines.size() - 1}, {}});
}

PbrMaterialFile::Entry& PbrMaterialFile::ownEntry(const std::string_view name)
{
  auto* entry = findEntry(name);
  if (!entry)
  {
    addMaterial(name);
    return m_entries.back();
  }
  if (entry->names.size() == 1)
  {
    return *entry;
  }

  // take the name out of the shared group
  const auto it = std::ranges::find_if(
    entry->names, [&](const auto& n) { return equalsIgnoreCase(n, name); });
  const auto position = static_cast<size_t>(it - entry->names.begin());
  const auto ownName = *it;
  const auto nameLine = entry->nameLines[position];
  const auto wasLast = position + 1 == entry->names.size();
  const auto sharedLines = entry->attributeLines;
  auto copied = std::vector<std::string>{};
  for (const auto index : sharedLines)
  {
    copied.push_back(m_lines[index]);
  }

  entry->names.erase(entry->names.begin() + static_cast<std::ptrdiff_t>(position));
  entry->nameLines.erase(
    entry->nameLines.begin() + static_cast<std::ptrdiff_t>(position));
  if (wasLast)
  {
    // the name before it now ends the group
    auto& previous = m_lines[entry->nameLines.back()];
    const auto comma = previous.rfind(',', content(previous).size());
    previous[comma] = ':';
  }
  eraseLine(nameLine);

  // its own entry at the end, with the shared attributes
  if (!m_lines.empty() && !content(m_lines.back()).empty())
  {
    insertLine(m_lines.size(), "");
  }
  insertLine(m_lines.size(), ownName + ":");
  auto own = Entry{{ownName}, {m_lines.size() - 1}, {}};
  for (auto& line : copied)
  {
    if (!line.empty() && line.back() == '\r')
    {
      line.pop_back(); // insertLine adds it back
    }
    insertLine(m_lines.size(), line);
    own.attributeLines.push_back(m_lines.size() - 1);
  }
  m_entries.push_back(std::move(own));
  return m_entries.back();
}

void PbrMaterialFile::setAttribute(
  const std::string_view name, const std::string_view key, const std::string_view value)
{
  auto& entry = ownEntry(name);

  for (auto it = entry.attributeLines.rbegin(); it != entry.attributeLines.rend(); ++it)
  {
    auto& line = m_lines[*it];
    const auto a = *splitAttributeLine(line);
    if (keyOf(line, a) == key)
    {
      line.replace(a.valueBegin, a.valueEnd - a.valueBegin, value);
      return;
    }
  }

  const auto after =
    entry.attributeLines.empty() ? entry.nameLines.back() : entry.attributeLines.back();
  const auto entryIndex = static_cast<size_t>(&entry - m_entries.data());
  insertLine(after + 1, indentation() + std::string{key} + " " + std::string{value});
  m_entries[entryIndex].attributeLines.push_back(after + 1);
}

bool PbrMaterialFile::removeAttribute(const std::string_view name, const std::string_view key)
{
  if (!hasMaterial(name))
  {
    return false;
  }
  auto& entry = ownEntry(name);
  const auto entryIndex = static_cast<size_t>(&entry - m_entries.data());

  auto toErase = std::vector<size_t>{};
  for (const auto index : entry.attributeLines)
  {
    const auto a = *splitAttributeLine(m_lines[index]);
    if (keyOf(m_lines[index], a) == key)
    {
      toErase.push_back(index);
    }
  }
  std::ranges::sort(toErase, std::greater<>{});
  for (const auto index : toErase)
  {
    eraseLine(index);
  }
  (void)entryIndex;
  return !toErase.empty();
}

std::string PbrMaterialFile::toString() const
{
  auto result = std::string{};
  for (size_t i = 0; i < m_lines.size(); ++i)
  {
    result += m_lines[i];
    if (i + 1 < m_lines.size() || m_endsWithNewline)
    {
      result += '\n';
    }
  }
  return result;
}

} // namespace tb::mdl
