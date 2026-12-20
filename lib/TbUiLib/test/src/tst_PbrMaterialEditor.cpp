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

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QtTest/QSignalSpy>

#include "mdl/PbrMaterialEditModel.h"
#include "ui/CatchConfig.h"
#include "ui/PbrMaterialEditor.h"

#include <catch2/catch_test_macros.hpp>

namespace tb::ui
{
namespace
{

mdl::PbrMaterialEditModel makeModel()
{
  const auto gameFile = mdl::PbrMaterialFile{R"(textures/e1u1/metal1_1:
	texture_base textures/e1u1/metal1_1.tga
	base_factor 2.5
)"};

  return mdl::PbrMaterialEditModel{
    "e1u1/metal1_1",
    {gameFile},
    "/q2rtx/mymod/materials/mymod.mat",
    mdl::PbrMaterialFile{},
    [](const auto&) { return false; }};
}

} // namespace

TEST_CASE("PbrMaterialEditor")
{
  auto editor = PbrMaterialEditor{makeModel()};

  auto changedSpy = QSignalSpy{&editor, &PbrMaterialEditor::attributeChanged};
  auto removedSpy = QSignalSpy{&editor, &PbrMaterialEditor::attributeRemoved};

  SECTION("Shows the effective values")
  {
    const auto comboBoxes = editor.findChildren<QComboBox*>();
    REQUIRE(comboBoxes.size() == 1);
    CHECK(comboBoxes.front()->currentText() == "REGULAR");

    const auto spinBoxes = editor.findChildren<QSpinBox*>();
    REQUIRE(spinBoxes.size() == 1);
    CHECK(spinBoxes.front()->value() == 215);

    const auto doubleSpinBoxes = editor.findChildren<QDoubleSpinBox*>();
    REQUIRE(doubleSpinBoxes.size() == 7);
    // base_factor, specular_factor, metalness_factor, roughness_override, ...
    CHECK(doubleSpinBoxes[0]->value() == 2.5);
    CHECK(doubleSpinBoxes[1]->value() == 1.0);
    CHECK(doubleSpinBoxes[3]->value() == -1.0);

    const auto lineEdits = editor.findChildren<QLineEdit*>();
    REQUIRE(lineEdits.size() >= 4);
    CHECK(lineEdits[0]->text() == "textures/e1u1/metal1_1.tga");
    CHECK(lineEdits[1]->text() == "");

    CHECK(changedSpy.isEmpty());
    CHECK(!editor.model().modified());
  }

  SECTION("Editing a widget sets the attribute and reports it")
  {
    // is_light, light_styles, bsp_radiance, synth_emissive
    const auto checkBoxes = editor.findChildren<QCheckBox*>();
    REQUIRE(checkBoxes.size() == 4);
    CHECK(!checkBoxes[0]->isChecked());
    CHECK(checkBoxes[1]->isChecked());

    checkBoxes[0]->setChecked(true);

    REQUIRE(changedSpy.size() == 1);
    CHECK(changedSpy.at(0) == QList<QVariant>{"textures/e1u1/metal1_1", "is_light", "1"});
    CHECK(editor.model().value("is_light") == "1");
    CHECK(editor.model().modified());

    const auto comboBoxes = editor.findChildren<QComboBox*>();
    comboBoxes.front()->setCurrentText("CHROME");

    REQUIRE(changedSpy.size() == 2);
    CHECK(
      changedSpy.at(1) == QList<QVariant>{"textures/e1u1/metal1_1", "kind", "CHROME"});
  }

  SECTION("setMaterialAttribute updates the widget")
  {
    editor.setMaterialAttribute("emissive_threshold", "100");

    REQUIRE(changedSpy.size() == 1);
    CHECK(
      changedSpy.at(0)
      == QList<QVariant>{"textures/e1u1/metal1_1", "emissive_threshold", "100"});
    CHECK(editor.findChildren<QSpinBox*>().front()->value() == 100);

    // updating the widget does not report the change again
    CHECK(changedSpy.size() == 1);
  }

  SECTION("resetMaterialAttribute removes the attribute and shows the default")
  {
    editor.resetMaterialAttribute("base_factor");

    CHECK(changedSpy.isEmpty());
    REQUIRE(removedSpy.size() == 1);
    CHECK(
      removedSpy.at(0) == QList<QVariant>{"textures/e1u1/metal1_1", "base_factor", "1"});
    CHECK(editor.model().value("base_factor") == std::nullopt);
    CHECK(editor.findChildren<QDoubleSpinBox*>().front()->value() == 1.0);

    // resetting an unset attribute reports nothing
    editor.resetMaterialAttribute("base_factor");
    CHECK(removedSpy.size() == 1);
  }

  SECTION("setPreviewWidget replaces the placeholder")
  {
    auto* preview = new QLabel{"preview"};
    editor.setPreviewWidget(preview);
    CHECK(preview->parent() != nullptr);
    CHECK(editor.findChildren<QLabel*>().contains(preview));
  }
}

} // namespace tb::ui
