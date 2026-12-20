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

#include <QDialog>

#include "mdl/PbrMaterialEditModel.h"

#include <filesystem>
#include <optional>
#include <functional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSlider;
class QSpinBox;
class QToolButton;
class QVBoxLayout;

namespace tb::mdl
{
class Map;
}

namespace tb::ui
{

/**
 * Edits one of Q2RTX's PBR materials (see mdl::PbrMaterialEditModel) and saves it to the
 * mod's own .mat file.
 *
 * Every edit is reported at once through attributeChanged and attributeRemoved, so that
 * a path-traced view can apply it live (q2pt_set_material_attribute).
 */
class PbrMaterialEditor : public QDialog
{
  Q_OBJECT
private:
  struct Row
  {
    std::string key;
    mdl::PbrMaterialFile::AttributeType type;
    QLabel* label = nullptr;
    QSlider* slider = nullptr;
    QDoubleSpinBox* doubleSpinBox = nullptr;
    QSpinBox* spinBox = nullptr;
    QCheckBox* checkBox = nullptr;
    QComboBox* comboBox = nullptr;
    QLineEdit* lineEdit = nullptr;
    QToolButton* resetButton = nullptr;
  };

  mdl::PbrMaterialEditModel m_model;
  std::vector<std::filesystem::path> m_imageSearchPaths;
  std::function<std::vector<std::string>()> m_gameImageLister;
  std::optional<std::vector<std::string>> m_gameImages;
  std::vector<Row> m_rows;
  QLabel* m_sourceLabel = nullptr;
  QVBoxLayout* m_previewLayout = nullptr;
  QWidget* m_previewPlaceholder = nullptr;
  bool m_updatingWidgets = false;

public:
  explicit PbrMaterialEditor(mdl::PbrMaterialEditModel model, QWidget* parent = nullptr);

  const mdl::PbrMaterialEditModel& model() const;

  /**
   * Folders on disk that the game file system reads (the game's search path and the
   * enabled mods). The browse button of an image starts in the last one and makes the
   * chosen file's path relative to the folder that holds it.
   */
  void setImageSearchPaths(std::vector<std::filesystem::path> imageSearchPaths);

  /**
   * Lists the images the game can load, packages (.pak, .pkz) included, as game paths.
   * With it, the browse button also offers a pick from the game's files; it is called
   * once, when that is first chosen.
   */
  void setGameImageLister(std::function<std::vector<std::string>()> gameImageLister);

  /**
   * Hook for a preview of the material on a sphere or cube, away from the map. Replaces
   * the placeholder beside the attributes; the editor takes ownership of the widget.
   */
  void setPreviewWidget(QWidget* previewWidget);

  /**
   * Sets an attribute as if it had been edited in its row. The value must be valid for
   * the attribute's type.
   */
  void setMaterialAttribute(const std::string& key, const std::string& value);

  /** Removes an attribute as if its reset button had been clicked. */
  void resetMaterialAttribute(const std::string& key);

  /** Writes the mod's .mat file. Returns whether it succeeded; shows an error if not. */
  bool save();

  void reject() override;

signals:
  /** An attribute was set to a new value; materialName is the .mat entry name. */
  void attributeChanged(
    const QString& materialName, const QString& key, const QString& value);

  /** An attribute was removed, so the material now uses Q2RTX's default value. */
  void attributeRemoved(
    const QString& materialName, const QString& key, const QString& defaultValue);

  /** The mod's .mat file was written. */
  void saved(const QString& path);

private:
  void createGui();
  QWidget* createRowEditor(Row& row);
  void updateRow(const Row& row);
  void updateSourceLabel();
  void browseImage(const Row& row);
  void browseImageOnDisk(const Row& row);
  void browseImageInGame(const Row& row);
  void applyEdit(const std::string& key, const std::string& value);
  Row* findRow(const std::string& key);
};

/**
 * Whether the PBR material editor can edit the map's materials: the game is Q2RTX and its
 * game folder is set.
 */
bool canEditPbrMaterials(const mdl::Map& map);

/**
 * Creates the PBR material editor for a material of the given map, by its texture name
 * (e.g. "e1u1/metal1_1"), reading the game's .mat files through the game file system and
 * saving to the mod's own .mat file (see mdl::PbrMaterialEditModel::modMaterialFilePath).
 *
 * The editor deletes itself when it is closed.
 */
PbrMaterialEditor* createPbrMaterialEditor(
  const mdl::Map& map, const std::string& textureName, QWidget* parent);

} // namespace tb::ui
