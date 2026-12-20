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

#include "ui/PathTracer.h"

#include "base/Logger.h"
#include "fs/DiskIO.h"
#include "fs/File.h"
#include "fs/FileSystem.h"
#include "fs/PathInfo.h"
#include "fs/PathMatcher.h"
#include "fs/Reader.h"
#include "fs/TraversalMode.h"
#include "gl/Camera.h"
#include "gl/PerspectiveCamera.h"
#include "vm/vec.h"
#include "mdl/PathTraceScene.h"
#include "ui/GlFunctions.h"

#include "kd/result.h"

#include <QImage>
#include <QLibrary>
#include <QOpenGLFunctions>
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef TB_WITH_Q2PT
#include "q2pt/q2pt.h"
#endif

namespace tb::ui
{

#ifdef TB_WITH_Q2PT

namespace
{

// GL_EXT_memory_object, GL_EXT_memory_object_fd, GL_EXT_semaphore(_fd)
constexpr GLenum GL_HANDLE_TYPE_OPAQUE_FD_EXT_ = 0x9586;
constexpr GLenum GL_DEDICATED_MEMORY_OBJECT_EXT_ = 0x9581;
constexpr GLenum GL_LAYOUT_GENERAL_EXT_ = 0x958D;
constexpr GLenum GL_DEVICE_UUID_EXT_ = 0x9597;
constexpr GLenum GL_TEXTURE_TILING_EXT_ = 0x9580;
constexpr GLenum GL_OPTIMAL_TILING_EXT_ = 0x9584;

using PFN_CreateMemoryObjects = void (*)(GLsizei, GLuint*);
using PFN_DeleteMemoryObjects = void (*)(GLsizei, const GLuint*);
using PFN_MemoryObjectParameteriv = void (*)(GLuint, GLenum, const GLint*);
using PFN_ImportMemoryFd = void (*)(GLuint, GLuint64, GLenum, GLint);
using PFN_TexStorageMem2D = void (*)(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLuint, GLuint64);
using PFN_GenSemaphores = void (*)(GLsizei, GLuint*);
using PFN_DeleteSemaphores = void (*)(GLsizei, const GLuint*);
using PFN_ImportSemaphoreFd = void (*)(GLuint, GLenum, GLint);
using PFN_WaitSemaphore = void (*)(
  GLuint, GLuint, const GLuint*, GLuint, const GLuint*, const GLenum*);
using PFN_SignalSemaphore = void (*)(
  GLuint, GLuint, const GLuint*, GLuint, const GLuint*, const GLenum*);
using PFN_GetUnsignedBytei_v = void (*)(GLenum, GLuint, GLubyte*);

struct GlExt
{
  PFN_CreateMemoryObjects createMemoryObjects = nullptr;
  PFN_DeleteMemoryObjects deleteMemoryObjects = nullptr;
  PFN_MemoryObjectParameteriv memoryObjectParameteriv = nullptr;
  PFN_ImportMemoryFd importMemoryFd = nullptr;
  PFN_TexStorageMem2D texStorageMem2D = nullptr;
  PFN_GenSemaphores genSemaphores = nullptr;
  PFN_DeleteSemaphores deleteSemaphores = nullptr;
  PFN_ImportSemaphoreFd importSemaphoreFd = nullptr;
  PFN_WaitSemaphore waitSemaphore = nullptr;
  PFN_SignalSemaphore signalSemaphore = nullptr;
  PFN_GetUnsignedBytei_v getUnsignedBytei_v = nullptr;

  bool load(QOpenGLContext& context)
  {
    const auto get = [&](auto& fn, const char* name, const char* fallback = nullptr) {
      auto p = context.getProcAddress(name);
      if (!p && fallback)
      {
        p = context.getProcAddress(fallback);
      }
      fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(p);
    };
    get(createMemoryObjects, "glCreateMemoryObjectsEXT");
    get(deleteMemoryObjects, "glDeleteMemoryObjectsEXT");
    get(memoryObjectParameteriv, "glMemoryObjectParameterivEXT");
    get(importMemoryFd, "glImportMemoryFdEXT");
    get(texStorageMem2D, "glTexStorageMem2DEXT");
    get(genSemaphores, "glGenSemaphoresEXT");
    get(deleteSemaphores, "glDeleteSemaphoresEXT");
    get(importSemaphoreFd, "glImportSemaphoreFdEXT");
    get(waitSemaphore, "glWaitSemaphoreEXT");
    get(signalSemaphore, "glSignalSemaphoreEXT");
    get(getUnsignedBytei_v, "glGetUnsignedBytei_vEXT");
    return true;
  }

  bool hasInterop() const
  {
    return createMemoryObjects && deleteMemoryObjects && memoryObjectParameteriv
           && importMemoryFd && texStorageMem2D && genSemaphores && deleteSemaphores
           && importSemaphoreFd && waitSemaphore && signalSemaphore && getUnsignedBytei_v;
  }
};

template <typename V, size_t N>
void copyVec(const V& v, float (&out)[N])
{
  for (size_t i = 0; i < N; ++i)
  {
    out[i] = v[i];
  }
}

struct Api
{
  decltype(&q2pt_create) create = nullptr;
  decltype(&q2pt_destroy) destroy = nullptr;
  decltype(&q2pt_resize) resize = nullptr;
  decltype(&q2pt_set_materials) setMaterials = nullptr;
  decltype(&q2pt_set_material_attribute) setMaterialAttribute = nullptr;
  decltype(&q2pt_set_world) setWorld = nullptr;
  decltype(&q2pt_set_camera) setCamera = nullptr;
  decltype(&q2pt_set_fog) setFog = nullptr;
  decltype(&q2pt_set_lights) setLights = nullptr;
  decltype(&q2pt_set_option) setOption = nullptr;
  decltype(&q2pt_accumulated_frames) accumulatedFrames = nullptr;
  decltype(&q2pt_get_vulkan) getVulkan = nullptr;
  decltype(&q2pt_create_shared_image) createSharedImage = nullptr;
  decltype(&q2pt_render_shared) renderShared = nullptr;
  decltype(&q2pt_destroy_shared_image) destroySharedImage = nullptr;
  decltype(&q2pt_render_to_memory) renderToMemory = nullptr;

  bool load(QLibrary& lib)
  {
    auto ok = true;
    const auto get = [&](auto& fn, const char* name) {
      fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(lib.resolve(name));
      ok = ok && fn != nullptr;
    };
    get(create, "q2pt_create");
    get(destroy, "q2pt_destroy");
    get(resize, "q2pt_resize");
    get(setMaterials, "q2pt_set_materials");
    get(setMaterialAttribute, "q2pt_set_material_attribute");
    get(setWorld, "q2pt_set_world");
    get(setCamera, "q2pt_set_camera");
    get(setFog, "q2pt_set_fog");
    get(setLights, "q2pt_set_lights");
    get(setOption, "q2pt_set_option");
    get(accumulatedFrames, "q2pt_accumulated_frames");
    get(getVulkan, "q2pt_get_vulkan");
    get(createSharedImage, "q2pt_create_shared_image");
    get(renderShared, "q2pt_render_shared");
    get(destroySharedImage, "q2pt_destroy_shared_image");
    get(renderToMemory, "q2pt_render_to_memory");
    return ok;
  }
};

} // namespace

struct PathTracer::Impl
{
  QLibrary library;
  Api api;
  q2pt_context_t* context = nullptr;
  const fs::FileSystem* fileSystem = nullptr;
  // the map's own .mat, asked for under mapMaterialName: from disk beside the map file,
  // or from the game's file system
  std::string mapMaterialName;
  std::filesystem::path mapMaterialDiskPath;
  std::filesystem::path mapMaterialGamePath;
  Logger* logger = nullptr;
  int width = 0, height = 0;
  bool hasWorld = false;
  uint32_t maxAccumulated = 500;

  std::vector<mdl::PathTraceScene::Light> lights;
  std::vector<q2pt_light_t> sentLights;
  bool lightsSent = false;
  vm::vec3f cameraPosition;

  // the picture in GL
  GlExt gl;
  bool glLoaded = false;
  bool triedShared = false;
  bool shared = false;
  bool firstSharedFrame = true;
  GLuint memoryObject = 0, texture = 0, readySemaphore = 0, releaseSemaphore = 0;
  std::vector<uint8_t> pixels;

  ~Impl()
  {
    if (context)
    {
      api.destroy(context);
    }
    // GL objects go with the view's context; the view deletes the path tracer while its
    // context is current
    releaseGl();
  }

  void releaseGl()
  {
    if (!glLoaded || !QOpenGLContext::currentContext())
    {
      return;
    }
    auto* f = &getGlFunctions("PathTracer::releaseGl", QOpenGLContext::currentContext());
    if (texture && f)
    {
      f->glDeleteTextures(1, &texture);
    }
    if (readySemaphore)
    {
      gl.deleteSemaphores(1, &readySemaphore);
    }
    if (releaseSemaphore)
    {
      gl.deleteSemaphores(1, &releaseSemaphore);
    }
    if (memoryObject)
    {
      gl.deleteMemoryObjects(1, &memoryObject);
    }
    texture = readySemaphore = releaseSemaphore = memoryObject = 0;
    shared = false;
    firstSharedFrame = true;
  }

  static void log(void* user, const q2pt_log_level_t level, const char* message)
  {
    auto& self = *static_cast<Impl*>(user);
    auto text = std::string_view{message};
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
    {
      text.remove_suffix(1);
    }
    if (text.empty())
    {
      return;
    }
    const auto logLevel = level == Q2PT_LOG_ERROR     ? LogLevel::Error
                          : level == Q2PT_LOG_WARNING ? LogLevel::Warn
                                                      : LogLevel::Debug;
    self.logger->log(logLevel, "Path tracer: " + std::string{text});
  }

  static void* loadFile(void* user, const char* path, size_t* size)
  {
    auto& self = *static_cast<Impl*>(user);
    const auto isMapMaterial = !self.mapMaterialName.empty() && path == self.mapMaterialName;
    auto file = isMapMaterial && !self.mapMaterialDiskPath.empty()
                  ? fs::Disk::openFile(self.mapMaterialDiskPath)
                      | kdl::transform([](auto f) { return std::shared_ptr<fs::File>{f}; })
                : isMapMaterial ? self.fileSystem->openFile(self.mapMaterialGamePath)
                                : self.fileSystem->openFile(path);
    if (file.is_error())
    {
      return nullptr;
    }
    auto reader = file.value()->reader();
    const auto n = reader.size();
    auto* data = static_cast<char*>(std::malloc(n ? n : 1));
    if (!data)
    {
      return nullptr;
    }
    try
    {
      reader.read(data, n);
    }
    catch (...)
    {
      std::free(data);
      return nullptr;
    }
    *size = n;
    return data;
  }

  static void freeFile(void*, void* data) { std::free(data); }

  bool sameGpu(QOpenGLContext&)
  {
    auto vk = q2pt_vulkan_t{};
    if (api.getVulkan(context, &vk) != Q2PT_OK)
    {
      return false;
    }
    GLubyte uuid[16] = {};
    gl.getUnsignedBytei_v(GL_DEVICE_UUID_EXT_, 0, uuid);
    return std::memcmp(uuid, vk.device_uuid, 16) == 0;
  }

  void makeTexture(QOpenGLFunctions_2_1& f)
  {
    f.glGenTextures(1, &texture);
    f.glBindTexture(GL_TEXTURE_2D, texture);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  }

  bool setUpShared(QOpenGLContext& glContext, QOpenGLFunctions_2_1& f)
  {
    if (!gl.hasInterop() || !sameGpu(glContext))
    {
      return false;
    }
    auto image = q2pt_shared_image_t{};
    if (api.createSharedImage(context, &image) != Q2PT_OK)
    {
      return false;
    }

    gl.createMemoryObjects(1, &memoryObject);
    const auto dedicated = GLint{image.dedicated ? 1 : 0};
    gl.memoryObjectParameteriv(memoryObject, GL_DEDICATED_MEMORY_OBJECT_EXT_, &dedicated);
    gl.importMemoryFd(
      memoryObject, image.memory_size, GL_HANDLE_TYPE_OPAQUE_FD_EXT_, image.memory_fd);

    makeTexture(f);
    f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_TILING_EXT_, GL_OPTIMAL_TILING_EXT_);
    gl.texStorageMem2D(
      GL_TEXTURE_2D,
      1,
      GL_RGBA8,
      GLsizei(image.width),
      GLsizei(image.height),
      memoryObject,
      0);

    gl.genSemaphores(1, &readySemaphore);
    gl.genSemaphores(1, &releaseSemaphore);
    gl.importSemaphoreFd(readySemaphore, GL_HANDLE_TYPE_OPAQUE_FD_EXT_, image.ready_semaphore_fd);
    gl.importSemaphoreFd(
      releaseSemaphore, GL_HANDLE_TYPE_OPAQUE_FD_EXT_, image.release_semaphore_fd);

    if (f.glGetError() != GL_NO_ERROR)
    {
      releaseGl();
      api.destroySharedImage(context);
      return false;
    }
    firstSharedFrame = true;
    return true;
  }

  bool setUpMemory(QOpenGLFunctions_2_1& f)
  {
    makeTexture(f);
    f.glTexImage2D(
      GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    pixels.resize(size_t(width) * size_t(height) * 4);
    return f.glGetError() == GL_NO_ERROR;
  }

  // Draws the texture over the whole viewport. A quad rather than a framebuffer blit, as
  // the view's framebuffer may be multisampled.
  void draw(QOpenGLFunctions_2_1& f)
  {
    f.glPushAttrib(GL_ALL_ATTRIB_BITS);
    f.glUseProgram(0);
    f.glDisable(GL_DEPTH_TEST);
    f.glDisable(GL_BLEND);
    f.glDisable(GL_CULL_FACE);
    f.glDepthMask(GL_FALSE);
    f.glActiveTexture(GL_TEXTURE0);
    f.glEnable(GL_TEXTURE_2D);
    f.glBindTexture(GL_TEXTURE_2D, texture);
    f.glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    f.glMatrixMode(GL_PROJECTION);
    f.glPushMatrix();
    f.glLoadIdentity();
    f.glMatrixMode(GL_MODELVIEW);
    f.glPushMatrix();
    f.glLoadIdentity();
    // the image's first row is the top
    f.glBegin(GL_QUADS);
    f.glTexCoord2f(0, 1);
    f.glVertex2f(-1, -1);
    f.glTexCoord2f(1, 1);
    f.glVertex2f(1, -1);
    f.glTexCoord2f(1, 0);
    f.glVertex2f(1, 1);
    f.glTexCoord2f(0, 0);
    f.glVertex2f(-1, 1);
    f.glEnd();
    f.glPopMatrix();
    f.glMatrixMode(GL_PROJECTION);
    f.glPopMatrix();
    f.glMatrixMode(GL_MODELVIEW);
    f.glBindTexture(GL_TEXTURE_2D, 0);
    f.glPopAttrib();
  }
};

PathTracer::PathTracer(std::unique_ptr<Impl> impl)
  : m_impl{std::move(impl)}
{
}

PathTracer::~PathTracer() = default;

bool PathTracer::compiledIn()
{
  return true;
}

std::filesystem::path PathTracer::defaultLibraryPath()
{
  return TB_Q2PT_DEFAULT_LIBRARY;
}

std::unique_ptr<PathTracer> PathTracer::create(
  const std::filesystem::path& libraryPath,
  const fs::FileSystem& gameFileSystem,
  Logger& logger,
  const int width,
  const int height,
  const std::filesystem::path& mapPath)
{
  auto impl = std::make_unique<Impl>();
  impl->fileSystem = &gameFileSystem;
  impl->logger = &logger;
  impl->width = std::max(width, 1);
  impl->height = std::max(height, 1);

  impl->library.setFileName(QString::fromStdString(libraryPath.string()));
  if (!impl->library.load())
  {
    logger.log(
      LogLevel::Error,
      "Path tracer: cannot load " + libraryPath.string() + ": "
        + impl->library.errorString().toStdString());
    return nullptr;
  }
  if (!impl->api.load(impl->library))
  {
    logger.log(
      LogLevel::Error,
      "Path tracer: " + libraryPath.string() + " lacks the q2pt calls this TrenchBroom needs");
    return nullptr;
  }

  // every materials/*.mat, by file name, as Q2RTX's MAT_Init reads them: the mod's own
  // file (the PBR material editor's) comes in after baseq2.mat
  auto materialPaths =
    gameFileSystem.find("materials", fs::TraversalMode::Flat, fs::makeExtensionPathMatcher({".mat"}))
    | kdl::value_or(std::vector<std::filesystem::path>{});
  std::ranges::sort(materialPaths, [](const auto& lhs, const auto& rhs) {
    return lhs.filename().string() < rhs.filename().string();
  });
  auto materialNames = std::vector<std::string>{};
  for (const auto& path : materialPaths)
  {
    materialNames.push_back("materials/" + path.filename().string());
  }

  // the map's own materials win, as Q2RTX's MAT_ChangeMap makes them do. q2pt reads every
  // file as materials/<name> and lets the source path that sorts last win, so the map's
  // file goes under a name after every materials/*.mat ('~' sorts after letters)
  if (!mapPath.empty())
  {
    const auto stem = mapPath.stem().string();
    const auto besideMap = mapPath.parent_path() / (stem + ".mat");
    const auto inGame = std::filesystem::path{"maps"} / (stem + ".mat");
    if (fs::Disk::pathInfo(besideMap) == fs::PathInfo::File)
    {
      impl->mapMaterialDiskPath = besideMap;
    }
    else if (gameFileSystem.pathInfo(inGame) == fs::PathInfo::File)
    {
      impl->mapMaterialGamePath = inGame;
    }
    if (!impl->mapMaterialDiskPath.empty() || !impl->mapMaterialGamePath.empty())
    {
      impl->mapMaterialName = "materials/~map/" + stem + ".mat";
      materialNames.push_back(impl->mapMaterialName);
    }
  }

  auto materialFiles = std::vector<const char*>{};
  for (const auto& name : materialNames)
  {
    materialFiles.push_back(name.c_str());
  }

  auto info = q2pt_create_info_t{};
  info.host.user = impl.get();
  info.host.log = &Impl::log;
  info.host.load_file = &Impl::loadFile;
  info.host.free_file = &Impl::freeFile;
  info.width = uint32_t(impl->width);
  info.height = uint32_t(impl->height);
  info.material_files = materialFiles.data();
  info.material_file_count = uint32_t(materialFiles.size());
  if (const auto r = impl->api.create(&info, &impl->context); r != Q2PT_OK)
  {
    impl->context = nullptr;
    logger.log(
      LogLevel::Error,
      r == Q2PT_ERROR_NO_RAY_TRACING ? "Path tracer: this GPU has no ray tracing"
                                     : "Path tracer: cannot start (q2pt_create -> "
                                         + std::to_string(int(r)) + ")");
    return nullptr;
  }
  // small editor views and god rays do not mix (see Q2RTX doc/q2pt-dependencies.md)
  impl->api.setOption(impl->context, "god_rays", 0.0f);
  return std::unique_ptr<PathTracer>{new PathTracer{std::move(impl)}};
}

void PathTracer::setScene(const mdl::PathTraceScene& scene)
{
  auto& d = *m_impl;

  auto materials = std::vector<q2pt_material_t>{};
  materials.reserve(scene.materials.size());
  for (const auto& m : scene.materials)
  {
    materials.push_back({m.name.c_str(), m.surfaceFlags, m.lightValue});
  }
  d.api.setMaterials(d.context, materials.data(), uint32_t(materials.size()));

  auto fog = std::vector<q2pt_fog_volume_t>{};
  for (const auto& f : scene.fogVolumes)
  {
    if (fog.size() == 8)
    {
      d.logger->log(LogLevel::Warn, "Path tracer: more than 8 fog volumes; the rest are left out");
      break;
    }
    auto v = q2pt_fog_volume_t{};
    copyVec(f.mins, v.mins);
    copyVec(f.maxs, v.maxs);
    copyVec(f.color, v.color);
    v.half_extinction_distance = f.halfExtinction;
    v.softface = f.softface;
    fog.push_back(v);
  }
  d.api.setFog(d.context, fog.data(), uint32_t(fog.size()));

  d.lights = scene.lights;
  d.lightsSent = false;

  if (scene.triangleCount() == 0)
  {
    d.hasWorld = false;
    return;
  }

  auto vertices = std::vector<q2pt_vertex_t>{};
  vertices.reserve(scene.vertices.size());
  for (const auto& v : scene.vertices)
  {
    auto q = q2pt_vertex_t{};
    copyVec(v.position, q.position);
    copyVec(v.normal, q.normal);
    copyVec(v.uv, q.uv);
    vertices.push_back(q);
  }
  auto mesh = q2pt_mesh_t{};
  mesh.vertices = vertices.data();
  mesh.vertex_count = uint32_t(vertices.size());
  mesh.indices = scene.indices.data();
  mesh.material_indices = scene.materialIndices.data();
  mesh.triangle_count = uint32_t(scene.triangleCount());
  const auto r = d.api.setWorld(d.context, &mesh, 1);
  d.hasWorld = r == Q2PT_OK;
  if (r != Q2PT_OK)
  {
    d.logger->log(
      LogLevel::Error, "Path tracer: the map was refused (" + std::to_string(int(r)) + ")");
  }
}

void PathTracer::setCamera(const gl::Camera& camera)
{
  auto& d = *m_impl;
  auto c = q2pt_camera_t{};
  d.cameraPosition = camera.position();
  copyVec(camera.position(), c.origin);
  copyVec(camera.direction(), c.forward);
  copyVec(camera.right(), c.right);
  copyVec(camera.up(), c.up);

  // TrenchBroom's perspective: tan(vertical half angle) = 0.75 tan(fov / 2)
  auto fov = 90.0f;
  if (const auto* perspective = dynamic_cast<const gl::PerspectiveCamera*>(&camera))
  {
    fov = perspective->zoomedFov();
  }
  const auto tanHalfV = 0.75f * std::tan(fov * float(M_PI) / 360.0f);
  const auto aspect = float(d.width) / float(d.height);
  c.fov_y = 2.0f * std::atan(tanHalfV) * 180.0f / float(M_PI);
  c.fov_x = 2.0f * std::atan(tanHalfV * aspect) * 180.0f / float(M_PI);
  c.z_near = camera.nearPlane();
  d.api.setCamera(d.context, &c);
}

namespace
{

q2pt_light_t toQ2pt(const mdl::PathTraceScene::Light& light, const float power)
{
  using Kind = mdl::PathTraceScene::Light::Kind;
  auto q = q2pt_light_t{};
  copyVec(light.origin, q.origin);
  copyVec(light.color * power, q.color);
  copyVec(light.direction, q.spot_direction);
  switch (light.kind)
  {
  case Kind::Sphere:
    // N&C RT Light: _naclightmax is the sphere's size in Q2RTX's irradiance
    q.kind = Q2PT_LIGHT_SPHERE;
    q.radius = std::max(light.maxDistance, 0.01f);
    break;
  case Kind::Spot:
    q.kind = Q2PT_LIGHT_WINDOWED_SPOT;
    q.radius = 1.0f;
    q.max_distance = std::max(light.maxDistance, 0.01f);
    q.umbra_angle = std::clamp(light.umbraAngle, 0.01f, 90.0f);
    q.penumbra_angle = std::clamp(light.penumbraAngle, 0.0f, q.umbra_angle);
    break;
  case Kind::Directional:
    q.kind = Q2PT_LIGHT_DIRECTIONAL;
    q.radius = 1.0f;
    break;
  }
  return q;
}

bool sameLights(const std::vector<q2pt_light_t>& a, const std::vector<q2pt_light_t>& b)
{
  return a.size() == b.size()
         && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
}

} // namespace

bool PathTracer::updateLights(const double seconds)
{
  auto& d = *m_impl;

  auto order = std::vector<size_t>(d.lights.size());
  for (size_t i = 0; i < order.size(); ++i)
  {
    order[i] = i;
  }
  constexpr auto maxLights = size_t(32);
  if (order.size() > maxLights)
  {
    std::ranges::partial_sort(order, order.begin() + maxLights, [&](size_t a, size_t b) {
      return vm::squared_distance(d.lights[a].origin, d.cameraPosition)
             < vm::squared_distance(d.lights[b].origin, d.cameraPosition);
    });
    order.resize(maxLights);
    std::ranges::sort(order);  // a stable order, so moving the camera alone changes nothing
  }

  auto animated = false;
  auto lights = std::vector<q2pt_light_t>{};
  lights.reserve(order.size());
  for (const auto i : order)
  {
    const auto& light = d.lights[i];
    animated = animated || (light.style.pattern.size() > 1 && light.style.hz > 0.0f);
    lights.push_back(toQ2pt(light, light.style.power(seconds)));
  }

  if (!d.lightsSent || !sameLights(lights, d.sentLights))
  {
    const auto r = d.api.setLights(d.context, lights.data(), uint32_t(lights.size()));
    if (r != Q2PT_OK)
    {
      d.logger->log(
        LogLevel::Warn,
        "Path tracer: the lights were refused (" + std::to_string(int(r)) + ")");
    }
    d.sentLights = std::move(lights);
    d.lightsSent = true;
  }
  return animated;
}

bool PathTracer::setMaterialAttribute(
  const std::string& material, const std::string& key, const std::string& value)
{
  auto& d = *m_impl;
  return d.api.setMaterialAttribute(d.context, material.c_str(), key.c_str(), value.c_str())
         == Q2PT_OK;
}

bool PathTracer::setOption(const std::string& name, const float value)
{
  auto& d = *m_impl;
  const auto ok = d.api.setOption(d.context, name.c_str(), value) == Q2PT_OK;
  if (ok && name == "max_accumulated_frames")
  {
    d.maxAccumulated = uint32_t(value);
  }
  return ok;
}

bool PathTracer::render(QOpenGLContext& glContext, const int width, const int height)
{
  auto& d = *m_impl;
  if (!d.hasWorld || width <= 0 || height <= 0)
  {
    return false;
  }
  auto* f = &getGlFunctions("PathTracer::render", &glContext);
  if (!f)
  {
    return false;
  }
  if (!d.glLoaded)
  {
    if (!d.gl.load(glContext))
    {
      return false;
    }
    d.glLoaded = true;
  }

  if (width != d.width || height != d.height)
  {
    d.releaseGl();
    if (d.shared)
    {
      d.api.destroySharedImage(d.context);
    }
    d.width = width;
    d.height = height;
    d.api.resize(d.context, uint32_t(width), uint32_t(height));
    d.triedShared = false;
  }

  if (!d.texture)
  {
    if (!d.triedShared)
    {
      d.triedShared = true;
      d.shared = d.setUpShared(glContext, *f);
      d.logger->log(
        LogLevel::Info,
        d.shared ? "Path tracer: sharing images with OpenGL"
                 : "Path tracer: no image sharing with OpenGL; copying through memory");
    }
    if (!d.shared && !d.setUpMemory(*f))
    {
      return false;
    }
  }

  if (d.shared)
  {
    const auto r = d.api.renderShared(d.context, !d.firstSharedFrame);
    if (r != Q2PT_OK)
    {
      return false;
    }
    const auto layout = GLenum{GL_LAYOUT_GENERAL_EXT_};
    d.gl.waitSemaphore(d.readySemaphore, 0, nullptr, 1, &d.texture, &layout);
    d.draw(*f);
    d.gl.signalSemaphore(d.releaseSemaphore, 0, nullptr, 1, &d.texture, &layout);
    f->glFlush();
    d.firstSharedFrame = false;
  }
  else
  {
    if (d.api.renderToMemory(d.context, d.pixels.data(), d.pixels.size()) != Q2PT_OK)
    {
      return false;
    }
    f->glBindTexture(GL_TEXTURE_2D, d.texture);
    f->glTexSubImage2D(
      GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, d.pixels.data());
    d.draw(*f);
  }
  return true;
}

bool PathTracer::saveStill(const std::filesystem::path& path)
{
  auto& d = *m_impl;
  if (!d.hasWorld)
  {
    return false;
  }
  auto image = QImage{d.width, d.height, QImage::Format_RGBA8888};
  if (
    d.api.renderToMemory(d.context, image.bits(), size_t(image.sizeInBytes())) != Q2PT_OK)
  {
    return false;
  }
  return image.save(QString::fromStdString(path.string()));
}

uint32_t PathTracer::accumulatedFrames() const
{
  return m_impl->api.accumulatedFrames(m_impl->context);
}

uint32_t PathTracer::maxAccumulatedFrames() const
{
  return m_impl->maxAccumulated;
}

bool PathTracer::usesSharedImage() const
{
  return m_impl->shared;
}

#else // TB_WITH_Q2PT

struct PathTracer::Impl
{
};

PathTracer::PathTracer(std::unique_ptr<Impl> impl)
  : m_impl{std::move(impl)}
{
}

PathTracer::~PathTracer() = default;

bool PathTracer::compiledIn()
{
  return false;
}

std::filesystem::path PathTracer::defaultLibraryPath()
{
  return {};
}

std::unique_ptr<PathTracer> PathTracer::create(
  const std::filesystem::path&,
  const fs::FileSystem&,
  Logger& logger,
  int,
  int,
  const std::filesystem::path&)
{
  logger.log(
    LogLevel::Error,
    "Path tracer: this TrenchBroom was built without q2pt (configure with Q2PT_ROOT)");
  return nullptr;
}

void PathTracer::setScene(const mdl::PathTraceScene&) {}
void PathTracer::setCamera(const gl::Camera&) {}
bool PathTracer::updateLights(double)
{
  return false;
}
bool PathTracer::setMaterialAttribute(const std::string&, const std::string&, const std::string&)
{
  return false;
}
bool PathTracer::setOption(const std::string&, float)
{
  return false;
}
bool PathTracer::render(QOpenGLContext&, int, int)
{
  return false;
}
bool PathTracer::saveStill(const std::filesystem::path&)
{
  return false;
}
uint32_t PathTracer::accumulatedFrames() const
{
  return 0;
}
uint32_t PathTracer::maxAccumulatedFrames() const
{
  return 0;
}
bool PathTracer::usesSharedImage() const
{
  return false;
}

#endif

} // namespace tb::ui
