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

#include "ui/PbrMaterialEditor.h"

#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>

#include "fs/FileSystem.h"
#include "fs/PathInfo.h"
#include "fs/PathMatcher.h"
#include "fs/TraversalMode.h"
#include "mdl/AssetManager.h"
#include "mdl/GameConfig.h"
#include "mdl/GameInfo.h"
#include "mdl/Map.h"
#include "mdl/Map_World.h"
#include "ui/DialogButtonLayout.h"
#include "ui/QPathUtils.h"
#include "ui/QStyleUtils.h"

#include "base/Macros.h"

#include "kd/contracts.h"
#include "kd/path_utils.h"
#include "kd/result.h"

#include <algorithm>
#include <cmath>

namespace tb::ui
{
namespace
{

using AttributeType = mdl::PbrMaterialFile::AttributeType;

constexpr auto SliderSteps = 1000;

/** The range the slider covers; the spin box accepts values beyond it. */
std::pair<double, double> sliderRange(const std::string_view key)
{
  if (key == "roughness_override")
  {
    return {-1.0, 1.0};
  }
  if (key == "metalness_factor")
  {
    return {0.0, 1.0};
  }
  if (key == "emissive_factor" || key == "default_radiance")
  {
    return {0.0, 16.0};
  }
  return {0.0, 4.0};
}

int toSliderPosition(const std::string_view key, const double value)
{
  const auto [min, max] = sliderRange(key);
  const auto t = std::clamp((value - min) / (max - min), 0.0, 1.0);
  return static_cast<int>(std::lround(t * SliderSteps));
}

double fromSliderPosition(const std::string_view key, const int position)
{
  const auto [min, max] = sliderRange(key);
  return min + (max - min) * static_cast<double>(position) / SliderSteps;
}

std::string formatFloat(const double value)
{
  return QString::number(value, 'g', 6).toStdString();
}

bool parseBool(const std::string& value)
{
  // as Q2RTX reads it
  return QString::fromStdString(value).toInt() != 0;
}

QString originText(const mdl::PbrMaterialEditModel& model)
{
  const auto modFile = pathAsQString(model.modFilePath());
  switch (model.origin())
  {
  case mdl::PbrMaterialEditModel::Origin::ModFile:
    return QObject::tr("Defined in %1").arg(modFile);
  case mdl::PbrMaterialEditModel::Origin::GameFile:
    return QObject::tr("Defined by the game; editing copies it into %1").arg(modFile);
  case mdl::PbrMaterialEditModel::Origin::New:
    return QObject::tr("New material; saving adds it to %1").arg(modFile);
    switchDefault();
  }
}

} // namespace

PbrMaterialEditor::PbrMaterialEditor(mdl::PbrMaterialEditModel model, QWidget* parent)
  : QDialog{parent}
  , m_model{std::move(model)}
{
  createGui();
}

const mdl::PbrMaterialEditModel& PbrMaterialEditor::model() const
{
  return m_model;
}

void PbrMaterialEditor::setImageSearchPaths(
  std::vector<std::filesystem::path> imageSearchPaths)
{
  m_imageSearchPaths = std::move(imageSearchPaths);
}

void PbrMaterialEditor::setGameImageLister(
  std::function<std::vector<std::string>()> gameImageLister)
{
  m_gameImageLister = std::move(gameImageLister);
  m_gameImages.reset();
}

void PbrMaterialEditor::setPreviewWidget(QWidget* previewWidget)
{
  contract_pre(previewWidget != nullptr);

  if (m_previewPlaceholder)
  {
    m_previewLayout->removeWidget(m_previewPlaceholder);
    delete m_previewPlaceholder;
    m_previewPlaceholder = nullptr;
  }
  m_previewLayout->addWidget(previewWidget, 1);
}

void PbrMaterialEditor::setMaterialAttribute(
  const std::string& key, const std::string& value)
{
  applyEdit(key, value);
  if (const auto* row = findRow(key))
  {
    updateRow(*row);
  }
}

void PbrMaterialEditor::resetMaterialAttribute(const std::string& key)
{
  if (m_model.removeAttribute(key))
  {
    emit attributeRemoved(
      QString::fromStdString(m_model.materialName()),
      QString::fromStdString(key),
      QString::fromStdString(
        mdl::PbrMaterialEditModel::defaultValue(key, m_model.emissiveThreshold())));
  }

  if (const auto* row = findRow(key))
  {
    updateRow(*row);
  }
  updateSourceLabel();
}

bool PbrMaterialEditor::save()
{
  return m_model.save() | kdl::transform([&]() {
           updateSourceLabel();
           emit saved(pathAsQString(m_model.modFilePath()));
           return true;
         })
         | kdl::transform_error([&](const auto& e) {
             QMessageBox::critical(
               this,
               tr("Saving the material failed"),
               QString::fromStdString(e.msg));
             return false;
           })
         | kdl::value();
}

void PbrMaterialEditor::reject()
{
  if (m_model.modified())
  {
    const auto answer = QMessageBox::question(
      this,
      tr("Unsaved Changes"),
      tr("Save the changes to %1?").arg(pathAsQString(m_model.modFilePath())),
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
      QMessageBox::Save);

    if (answer == QMessageBox::Cancel || (answer == QMessageBox::Save && !save()))
    {
      return;
    }
  }
  QDialog::reject();
}

void PbrMaterialEditor::createGui()
{
  setWindowIconTB(this);
  setWindowTitle(
    tr("PBR Material: %1").arg(QString::fromStdString(m_model.textureName())));

  auto* nameLabel = new QLabel{QString::fromStdString(m_model.materialName())};
  setHeaderStyle(nameLabel);
  nameLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

  m_sourceLabel = new QLabel{};
  m_sourceLabel->setWordWrap(true);
  setInfoStyle(m_sourceLabel);

  auto* grid = new QGridLayout{};
  grid->setColumnStretch(1, 1);

  for (const auto& info : mdl::PbrMaterialFile::knownAttributes())
  {
    m_rows.push_back(Row{std::string{info.name}, info.type});
  }

  for (size_t i = 0; i < m_rows.size(); ++i)
  {
    auto& row = m_rows[i];
    const auto gridRow = static_cast<int>(i);

    row.label = new QLabel{QString::fromStdString(row.key)};

    row.resetButton = new QToolButton{};
    row.resetButton->setText(tr("Reset"));
    row.resetButton->setToolTip(
      tr("Remove %1 from the material, so that it uses Q2RTX's default value")
        .arg(QString::fromStdString(row.key)));
    connect(row.resetButton, &QToolButton::clicked, this, [&, key = row.key]() {
      resetMaterialAttribute(key);
    });

    grid->addWidget(row.label, gridRow, 0);
    grid->addWidget(createRowEditor(row), gridRow, 1);
    grid->addWidget(row.resetButton, gridRow, 2);
  }

  for (const auto& row : m_rows)
  {
    updateRow(row);
  }
  updateSourceLabel();

  auto* attributesWidget = new QWidget{};
  attributesWidget->setLayout(grid);

  auto* scrollArea = new QScrollArea{};
  scrollArea->setWidget(attributesWidget);
  scrollArea->setWidgetResizable(true);
  scrollArea->setFrameShape(QFrame::NoFrame);

  // Placeholder for a preview of the material on a sphere or cube; see setPreviewWidget.
  auto* previewPlaceholder = new QLabel{tr("Material preview")};
  previewPlaceholder->setAlignment(Qt::AlignCenter);
  previewPlaceholder->setMinimumSize(192, 192);
  setInfoStyle(previewPlaceholder);
  m_previewPlaceholder = previewPlaceholder;

  m_previewLayout = new QVBoxLayout{};
  m_previewLayout->setContentsMargins(QMargins{});
  m_previewLayout->addWidget(m_previewPlaceholder, 1);

  auto* bodyLayout = new QHBoxLayout{};
  bodyLayout->addWidget(scrollArea, 1);
  bodyLayout->addLayout(m_previewLayout, 0);

  auto* buttonBox = new QDialogButtonBox{};
  auto* saveButton = buttonBox->addButton(QDialogButtonBox::Save);
  saveButton->setToolTip(tr("Write the material to the mod's .mat file"));
  auto* closeButton = buttonBox->addButton(QDialogButtonBox::Close);
  closeButton->setToolTip(tr("Close this window"));

  connect(saveButton, &QPushButton::clicked, this, [&]() { save(); });
  connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

  auto* innerLayout = new QVBoxLayout{};
  innerLayout->addWidget(nameLabel);
  innerLayout->addWidget(m_sourceLabel);
  innerLayout->addLayout(bodyLayout, 1);

  auto* outerLayout = new QVBoxLayout{};
  outerLayout->setContentsMargins(QMargins{});
  outerLayout->setSpacing(0);
  outerLayout->addLayout(innerLayout, 1);
  outerLayout->addLayout(wrapDialogButtonBox(buttonBox), 0);
  insertTitleBarSeparator(outerLayout);

  setLayout(outerLayout);
  setMinimumSize(720, 560);
}

QWidget* PbrMaterialEditor::createRowEditor(Row& row)
{
  const auto key = row.key;

  switch (row.type)
  {
  case AttributeType::Float: {
    row.slider = new QSlider{Qt::Horizontal};
    row.slider->setRange(0, SliderSteps);

    row.doubleSpinBox = new QDoubleSpinBox{};
    row.doubleSpinBox->setRange(-1000.0, 1000.0);
    row.doubleSpinBox->setDecimals(3);
    row.doubleSpinBox->setSingleStep(0.05);
    row.doubleSpinBox->setKeyboardTracking(false);

    connect(row.slider, &QSlider::valueChanged, this, [&, key](const int position) {
      if (!m_updatingWidgets)
      {
        setMaterialAttribute(key, formatFloat(fromSliderPosition(key, position)));
      }
    });
    connect(
      row.doubleSpinBox,
      &QDoubleSpinBox::valueChanged,
      this,
      [&, key](const double value) {
        if (!m_updatingWidgets)
        {
          setMaterialAttribute(key, formatFloat(value));
        }
      });

    auto* widget = new QWidget{};
    auto* layout = new QHBoxLayout{};
    layout->setContentsMargins(QMargins{});
    layout->addWidget(row.slider, 1);
    layout->addWidget(row.doubleSpinBox, 0);
    widget->setLayout(layout);
    return widget;
  }
  case AttributeType::Int: {
    row.spinBox = new QSpinBox{};
    row.spinBox->setRange(0, 255);
    row.spinBox->setKeyboardTracking(false);
    connect(row.spinBox, &QSpinBox::valueChanged, this, [&, key](const int value) {
      if (!m_updatingWidgets)
      {
        setMaterialAttribute(key, std::to_string(value));
      }
    });
    return row.spinBox;
  }
  case AttributeType::Bool: {
    row.checkBox = new QCheckBox{};
    connect(row.checkBox, &QCheckBox::toggled, this, [&, key](const bool checked) {
      if (!m_updatingWidgets)
      {
        setMaterialAttribute(key, checked ? "1" : "0");
      }
    });
    return row.checkBox;
  }
  case AttributeType::Kind: {
    row.comboBox = new QComboBox{};
    for (const auto kind : mdl::PbrMaterialFile::kinds())
    {
      row.comboBox->addItem(QString::fromUtf8(kind.data(), qsizetype(kind.size())));
    }
    connect(
      row.comboBox,
      &QComboBox::currentTextChanged,
      this,
      [&, key](const QString& text) {
        if (!m_updatingWidgets)
        {
          setMaterialAttribute(key, text.toStdString());
        }
      });
    return row.comboBox;
  }
  case AttributeType::Image: {
    row.lineEdit = new QLineEdit{};
    row.lineEdit->setPlaceholderText(tr("none"));
    connect(row.lineEdit, &QLineEdit::editingFinished, this, [&, key]() {
      if (auto* r = findRow(key); r && !m_updatingWidgets)
      {
        const auto text = r->lineEdit->text().trimmed().toStdString();
        if (text != m_model.effectiveValue(key))
        {
          if (text.empty())
          {
            resetMaterialAttribute(key);
          }
          else
          {
            setMaterialAttribute(key, text);
          }
        }
      }
    });

    auto* browseButton = new QToolButton{};
    browseButton->setText("...");
    browseButton->setToolTip(tr("Choose an image from the game or a folder"));
    connect(browseButton, &QToolButton::clicked, this, [&, key]() {
      if (const auto* r = findRow(key))
      {
        browseImage(*r);
      }
    });

    auto* widget = new QWidget{};
    auto* layout = new QHBoxLayout{};
    layout->setContentsMargins(QMargins{});
    layout->addWidget(row.lineEdit, 1);
    layout->addWidget(browseButton, 0);
    widget->setLayout(layout);
    return widget;
  }
    switchDefault();
  }
}

void PbrMaterialEditor::updateRow(const Row& row)
{
  const auto isSet = m_model.value(row.key).has_value();
  const auto value = m_model.effectiveValue(row.key);

  const auto blocked = m_updatingWidgets;
  m_updatingWidgets = true;

  if (isSet)
  {
    setEmphasizedStyle(row.label);
  }
  else
  {
    setUnemphasizedSTyle(row.label);
  }
  row.resetButton->setEnabled(isSet);

  switch (row.type)
  {
  case AttributeType::Float: {
    const auto number = QString::fromStdString(value).toDouble();
    row.doubleSpinBox->setValue(number);
    row.slider->setValue(toSliderPosition(row.key, number));
    break;
  }
  case AttributeType::Int:
    row.spinBox->setValue(QString::fromStdString(value).toInt());
    break;
  case AttributeType::Bool:
    row.checkBox->setChecked(parseBool(value));
    break;
  case AttributeType::Kind: {
    const auto text = QString::fromStdString(value).toUpper();
    if (row.comboBox->findText(text) < 0)
    {
      // keep values Q2RTX may know but this editor doesn't
      row.comboBox->addItem(text);
    }
    row.comboBox->setCurrentText(text);
    break;
  }
  case AttributeType::Image:
    row.lineEdit->setText(QString::fromStdString(value));
    break;
    switchDefault();
  }

  m_updatingWidgets = blocked;
}

void PbrMaterialEditor::updateSourceLabel()
{
  m_sourceLabel->setText(originText(m_model));
}

void PbrMaterialEditor::browseImage(const Row& row)
{
  if (!m_gameImageLister)
  {
    browseImageOnDisk(row);
    return;
  }

  auto menu = QMenu{this};
  auto* inGame = menu.addAction(tr("From the Game's Files (Packages Too)..."));
  auto* onDisk = menu.addAction(tr("From a Folder..."));
  const auto* chosen = menu.exec(QCursor::pos());
  if (chosen == inGame)
  {
    browseImageInGame(row);
  }
  else if (chosen == onDisk)
  {
    browseImageOnDisk(row);
  }
}

void PbrMaterialEditor::browseImageInGame(const Row& row)
{
  if (!m_gameImages)
  {
    m_gameImages = m_gameImageLister();
  }

  auto dialog = QDialog{this};
  dialog.setWindowTitle(tr("Choose %1").arg(QString::fromStdString(row.key)));
  auto* filter = new QLineEdit{};
  filter->setPlaceholderText(tr("Filter"));
  filter->setClearButtonEnabled(true);
  auto* list = new QListWidget{};
  for (const auto& image : *m_gameImages)
  {
    list->addItem(QString::fromStdString(image));
  }
  if (const auto current = row.lineEdit->text(); !current.isEmpty())
  {
    if (const auto found = list->findItems(current, Qt::MatchExactly); !found.isEmpty())
    {
      list->setCurrentItem(found.front());
    }
  }
  auto* buttons = new QDialogButtonBox{QDialogButtonBox::Ok | QDialogButtonBox::Cancel};
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
  connect(filter, &QLineEdit::textChanged, list, [list](const QString& text) {
    for (int i = 0; i < list->count(); ++i)
    {
      auto* item = list->item(i);
      item->setHidden(!item->text().contains(text, Qt::CaseInsensitive));
    }
  });

  auto* layout = new QVBoxLayout{};
  layout->addWidget(filter);
  layout->addWidget(list, 1);
  layout->addWidget(buttons);
  dialog.setLayout(layout);
  dialog.resize(480, 520);

  if (dialog.exec() == QDialog::Accepted && list->currentItem())
  {
    setMaterialAttribute(row.key, list->currentItem()->text().toStdString());
  }
}

void PbrMaterialEditor::browseImageOnDisk(const Row& row)
{
  const auto startDir =
    m_imageSearchPaths.empty() ? QString{} : pathAsQString(m_imageSearchPaths.back());

  const auto fileName = QFileDialog::getOpenFileName(
    this,
    tr("Choose %1").arg(QString::fromStdString(row.key)),
    startDir,
    tr("Images (*.tga *.png *.jpg);;All files (*)"));
  if (fileName.isEmpty())
  {
    return;
  }

  const auto path = pathFromQString(fileName);
  for (auto it = m_imageSearchPaths.rbegin(); it != m_imageSearchPaths.rend(); ++it)
  {
    if (kdl::path_has_prefix(path, *it))
    {
      setMaterialAttribute(row.key, path.lexically_relative(*it).generic_string());
      return;
    }
  }

  QMessageBox::warning(
    this,
    tr("Image outside the game"),
    tr("%1 is not in the game's folders, so Q2RTX cannot load it.").arg(fileName));
}

void PbrMaterialEditor::applyEdit(const std::string& key, const std::string& value)
{
  m_model.setAttribute(key, value);
  updateSourceLabel();
  emit attributeChanged(
    QString::fromStdString(m_model.materialName()),
    QString::fromStdString(key),
    QString::fromStdString(value));
}

PbrMaterialEditor::Row* PbrMaterialEditor::findRow(const std::string& key)
{
  const auto it =
    std::ranges::find_if(m_rows, [&](const auto& row) { return row.key == key; });
  return it != m_rows.end() ? &*it : nullptr;
}

bool canEditPbrMaterials(const mdl::Map& map)
{
  // the editor saves into the game folder, so it needs one
  return map.gameInfo().gameConfig.name == "Q2RTX" && !map.gamePath().empty();
}

PbrMaterialEditor* createPbrMaterialEditor(
  const mdl::Map& map, const std::string& textureName, QWidget* parent)
{
  const auto& gameConfig = map.gameInfo().gameConfig;
  const auto& gamePath = map.gamePath();
  const auto& baseDir = gameConfig.fileSystemConfig.searchPath;

  const auto mods = mdl::enabledMods(map);
  const auto mod = mods.empty() ? baseDir.string() : mods.back();
  const auto modFilePath = mdl::PbrMaterialEditModel::modMaterialFilePath(gamePath, mod);

  const auto& fileSystem = map.assetManager().gameFileSystem();
  const auto gameFiles =
    mdl::PbrMaterialEditModel::loadGameMaterialFiles(fileSystem, modFilePath.filename());

  auto modFile = mdl::PbrMaterialEditModel::loadMaterialFileFromDisk(modFilePath)
                 | kdl::value_or(mdl::PbrMaterialFile{});

  const auto fileExists = [&](const std::filesystem::path& path) {
    return fileSystem.pathInfo(path) == fs::PathInfo::File;
  };

  auto* editor = new PbrMaterialEditor{
    mdl::PbrMaterialEditModel{
      textureName, gameFiles, modFilePath, std::move(modFile), fileExists},
    parent};
  editor->setAttribute(Qt::WA_DeleteOnClose);

  auto searchPaths = std::vector<std::filesystem::path>{gamePath / baseDir};
  for (const auto& enabledMod : mods)
  {
    searchPaths.push_back(gamePath / enabledMod);
  }
  editor->setImageSearchPaths(std::move(searchPaths));

  // the game's file system reads inside .pak and .pkz packages, which a file dialog cannot
  editor->setGameImageLister([&fileSystem]() {
    auto images = std::vector<std::string>{};
    const auto matcher = fs::makeExtensionPathMatcher({".tga", ".png", ".jpg"});
    for (const auto* dir : {"textures", "models", "env", "pics", "sprites"})
    {
      if (fileSystem.pathInfo(dir) == fs::PathInfo::Directory)
      {
        for (const auto& path :
             fileSystem.find(dir, fs::TraversalMode::Recursive, matcher)
               | kdl::value_or(std::vector<std::filesystem::path>{}))
        {
          images.push_back(path.generic_string());
        }
      }
    }
    std::ranges::sort(images);
    images.erase(std::unique(images.begin(), images.end()), images.end());
    return images;
  });

  return editor;
}

} // namespace tb::ui
