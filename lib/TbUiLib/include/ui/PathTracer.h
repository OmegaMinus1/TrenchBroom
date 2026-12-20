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

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

class QOpenGLContext;

namespace tb
{
class Logger;

namespace fs
{
class FileSystem;
}

namespace gl
{
class Camera;
}

namespace mdl
{
struct PathTraceScene;
}

namespace ui
{

/**
 * The path-traced 3D view's renderer: Q2RTX's path tracer (libq2pt.so, loaded at run time
 * so TrenchBroom builds and runs without it) fed with the map, drawn into the current
 * OpenGL framebuffer. The picture comes through a shared image (GL_EXT_memory_object_fd)
 * where the driver can, and through memory otherwise.
 *
 * All calls happen on the GUI thread with the view's GL context current.
 */
class PathTracer
{
public:
  struct Impl;

private:
  std::unique_ptr<Impl> m_impl;

  explicit PathTracer(std::unique_ptr<Impl> impl);

public:
  ~PathTracer();

  /**
   * Loads the library and creates the renderer, or returns nullptr and logs why. Files
   * (shaders, textures, materials) are read through the game's file system, which must
   * outlive the path tracer.
   *
   * With mapPath, the map's own materials are loaded after materials/*.mat and win over
   * them, as in the game: <map>.mat beside the map file, otherwise maps/<map>.mat in the
   * game's file system.
   */
  static std::unique_ptr<PathTracer> create(
    const std::filesystem::path& libraryPath,
    const fs::FileSystem& gameFileSystem,
    Logger& logger,
    int width,
    int height,
    const std::filesystem::path& mapPath = {});

  /** Whether this build of TrenchBroom can use libq2pt at all. */
  static bool compiledIn();

  /** Where the build expects libq2pt.so (Q2PT_ROOT/build), empty without q2pt. */
  static std::filesystem::path defaultLibraryPath();

  void setScene(const mdl::PathTraceScene& scene);
  void setCamera(const gl::Camera& camera);

  /**
   * Sends the scene's lights as they are `seconds` into their light styles: the 32
   * nearest the camera, as q2pt takes at most 32. Only calls q2pt when they changed.
   * Returns whether any light animates, so the view knows to keep repainting.
   */
  bool updateLights(double seconds);
  bool setMaterialAttribute(
    const std::string& material, const std::string& key, const std::string& value);
  bool setOption(const std::string& name, float value);

  /**
   * Renders one frame and draws it over the whole viewport of the bound framebuffer
   * (width x height device pixels). Returns false if nothing could be drawn.
   */
  bool render(QOpenGLContext& context, int width, int height);

  /** Frames accumulated in the current picture; the view keeps repainting while this is
   * below maxAccumulatedFrames(). */
  uint32_t accumulatedFrames() const;
  uint32_t maxAccumulatedFrames() const;

  /** Renders one more frame and saves it as an image (format by the extension). */
  bool saveStill(const std::filesystem::path& path);

  /** Whether the picture comes through a shared image (false: through memory). */
  bool usesSharedImage() const;
};

} // namespace ui
} // namespace tb
