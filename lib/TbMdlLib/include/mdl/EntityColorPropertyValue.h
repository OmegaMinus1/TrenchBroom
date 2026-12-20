/*
 Copyright (C) 2010 Kristian Duske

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

#include "base/Color.h"
#include "base/Result.h"
#include "mdl/EntityDefinition.h"

#include "kd/reflection_decl.h"

#include <optional>
#include <string>
#include <vector>

namespace tb::mdl
{

/**
 * Color default values can have extra values, e.g. brightness. These are not strictly
 * typed, so we just parse them as float.
 */
struct EntityColorPropertyValue
{
  Rgb color;
  std::vector<float> extraComponents;

  kdl_reflect_decl(EntityColorPropertyValue, color, extraComponents);
};

Result<EntityColorPropertyValue> parseEntityColorPropertyValue(
  const EntityDefinition* entityDefinition,
  const std::string& propertyKey,
  const std::string& propertyValue);

/**
 * A float colour brighter than 1, as path-traced lights use ("8000 0 0"): its hue as a
 * 0 to 1 colour and the brightness it was divided by. Only for properties the entity
 * definition declares as 0 to 1 colours (color1), where values above 1 cannot be 0 to
 * 255 bytes; nothing for other properties, colours within 0 to 1 or values that are not
 * three numbers.
 */
struct HdrEntityColor
{
  RgbF hue;
  float scale = 1.0f;
  std::vector<float> extraComponents;  // what follows the colour, e.g. a brightness
};

std::optional<HdrEntityColor> parseHdrEntityColor(
  const EntityDefinition* entityDefinition,
  const std::string& propertyKey,
  const std::string& propertyValue);

/** The colour times scale, as "r g b" floats followed by the extra components. */
std::string hdrEntityColorToString(
  const RgbF& hue, float scale, const std::vector<float>& extraComponents);

Result<std::string> entityColorPropertyToString(
  const EntityDefinition* entityDefinition,
  const std::string& propertyKey,
  const EntityColorPropertyValue& entityColorPropertyValue);

} // namespace tb::mdl
