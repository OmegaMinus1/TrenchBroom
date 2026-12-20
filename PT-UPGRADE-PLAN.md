# TrenchBroom path-traced upgrade — plan

Forks (2026-12-20):
- TrenchBroom: github.com/OmegaMinus1/TrenchBroom, cloned at /home/om1/TrenchBroom
  (master 88e2656a1, after v2026.3-RC1; last release v2026.2). `upstream` = TrenchBroom/TrenchBroom.
- Q2RTX: github.com/OmegaMinus1/Q2RTX, cloned at /home/om1/Q2RTX
  (master f2526e9a = v1.8.1 + "project discontinued" readme). `upstream` = NVIDIA/Q2RTX.
  NVIDIA no longer maintains it, so all further work on it happens in our fork.

Goal: a TrenchBroom that shows the map path traced while you edit, using Q2RTX's renderer.
The user supplies **true moving PT lights and fog**. This plan builds everything around
them and leaves a clean slot where they plug in.

## What we start from

**TrenchBroom**
- C++20, CMake, Qt. Libraries in /home/om1/TrenchBroom/lib (TbRenderLib, TbGlLib, TbUiLib, ...).
- Every view is a `QOpenGLWidget` using **OpenGL 2.1** functions
  (/home/om1/TrenchBroom/lib/TbUiLib/include/ui/RenderView.h, MapView3D.h).
- It has a Quake 2 game config (/home/om1/TrenchBroom/app/TrenchBroom/resources/games/Quake2)
  with compile tools, but nothing for Q2RTX's materials or lights.
- Its commit rules are in /home/om1/TrenchBroom/AGENTS.md
  (Refactor/Cleanup/Prepare/Test/Change prefixes, clang-format, Catch2 tests). We keep to them.

**Q2RTX**
- C, Vulkan RT, about 25k lines in /home/om1/Q2RTX/src/refresh/vkpt, GLSL in its `shader/` folder.
- It is welded to a compiled BSP:
  - Static lights are emissive polygons, sorted into per-cluster light lists using the PVS
    (bsp_mesh.c, light_lists.h; up to 4096 polygons and 16384 lists).
  - Dynamic lights: `MAX_LIGHT_SOURCES` 32, spheres and spots (main.c `add_dlights`).
  - Fog: `MAX_FOG_VOLUMES` 8 axis-aligned boxes, set only from the `fog` console command (fog.c).
- Both limits are exactly what the user's moving lights and fog replace.

## Recommended route

Two tracks, the cheap one first so there is something useful within days:

1. **Live link:** TrenchBroom drives a running Q2RTX.
2. **Embedded viewport:** Q2RTX's path tracer inside TrenchBroom's 3D view.

Track 1 uses the real game renderer unchanged, so it also becomes the reference that
Track 2 is checked against.

### Phase 0: build both as they are (half a day)
- Build Q2RTX on Linux (`/home/om1/Q2RTX/build`). It needs the Q2 demo or full game data
  in baseq2, plus `blue_noise.pkz` and `q2rtx_media.pkz`.
- Build TrenchBroom (`/home/om1/TrenchBroom/build`) and run TbRenderLibTest and TbUiLibTest.
- Set up Q2 compile tools for the test map: ericw-tools `qbsp -q2bsp`, `vis`, `light`.
  Q2RTX ignores lightmaps, but it needs the PVS for light lists.
- Done when: a TrenchBroom-made .map compiles and loads in Q2RTX.

### Phase 1: Q2RTX game profile in TrenchBroom (1–2 days)
- **Game config:** a new `Q2RTX` profile under /home/om1/TrenchBroom/app/TrenchBroom/resources/games/Q2RTX,
  copied from Quake2 and adding:
  - Q2RTX material preview: read `materials/*.mat` and pair the `_n` normal and
    `_light` emissive maps with each texture.
  - Emissive surfaces shown bright in the GL view.
- **Entities (FGD):**
  - Q2RTX's own keys (sky, `_minlight`).
  - A `fog_volume` brush entity (colour, half-extinction distance, soft face) that replaces typing `fog` commands.
  - The user's light and fog entities, which they define. We add the FGD entries and the
    hooks to carry them; the keys are theirs to name.
- **Compile profile:** qbsp, vis, then launch Q2RTX on the map.
- Done when: a Q2RTX map is authored, compiled and launched from TrenchBroom, with fog volumes from entities.

### Phase 2: live link (2–4 days)
- Q2RTX side (our fork):
  - A localhost socket, with commands for the camera, reloading the map, and setting fog and lights.
  - The reload keeps the camera and keeps the GPU resources it can.
- TrenchBroom side, a `Q2RtxLink` in TbUiLib:
  - Sends the 3D camera every frame, so the RTX window follows the editor view.
  - Sends entity property edits at once (fog colour and density, light colour and intensity),
    with no recompile.
  - Recompiles and reloads in the background after brush edits (debounced, `qbsp` with `vis -fast`).
- The user's moving lights and fog go across this link first. That proves their data format
  before any embedding work.
- Done when: moving a fog entity's colour slider changes the RTX window live, and brush edits
  show up after a recompile.

### Phase 3: Q2RTX renderer as a library (1–2 weeks)
- Split /home/om1/Q2RTX/src/refresh/vkpt into `libq2pt`, with a small C API that has no Quake
  globals in it:
  - `pt_create(VkInstance/device or own)`, `pt_set_meshes`, `pt_set_materials`.
  - `pt_set_camera`, `pt_set_lights`, `pt_set_fog`.
  - `pt_render(out VkImage)`, `pt_reset_accumulation`.
- **No BSP:** a triangle-soup world path.
  - One cluster that sees everything, so every emissive polygon goes in one light list.
  - Fine for editor-sized maps. Past a few thousand emitters, add a grid of light lists in place of PVS clusters.
- **Light and fog slot for the user's code:**
  - `pt_set_lights` and `pt_set_fog` pass the user's structures straight through to their shaders.
  - The fixed 32 / 8 arrays go behind that interface, and nothing of ours depends on their layout.
- Q2RTX the game keeps working on top of `libq2pt` ("don't break PT": the game's PT output
  must match before and after, checked by comparing frames on fixed demo timedemos).

### Phase 4: PT viewport in TrenchBroom (1–2 weeks)
- A new `PathTraceRenderer` in TbRenderLib feeds `libq2pt`:
  - TrenchBroom's brush faces as triangles, rebuilt per changed node, not the whole map.
  - Entity models (md2) as instances.
  - Materials from the Phase 1 loader.
- Getting the picture on screen:
  - Vulkan renders into an exportable image, shared with the GL view through
    `GL_EXT_memory_object_fd` and `GL_EXT_semaphore_fd`.
  - Drawn as a full-screen quad, then TrenchBroom's GL overlays (selection, handles, grid,
    gizmos) are drawn on top as now. So every editor tool keeps working in PT mode.
  - Fallback where interop is missing: read back to a PBO (slower, still usable).
- A "Path traced" toggle on the 3D view, beside the existing render modes.
  - Moving the camera or editing resets accumulation; the picture refines while idle.
  - Q2RTX's ASVGF denoiser keeps moving views clean.
- Done when: the 3D view can switch between GL and PT, and you can select, move and clip
  brushes in PT mode.

### Phase 4b: PBR material editor (user requirement, 2026-12-20)
TrenchBroom gets an editor for Q2RTX's PBR materials, the `.mat` files under `materials/`
(`baseq2/materials/baseq2.mat` alone holds about 2,370 entries). One entry per texture name:
- textures: `texture_base`, `texture_normals` (roughness in alpha), `texture_emissive`,
  `texture_mask`;
- factors: `base_factor`, `specular_factor`, `metalness_factor`, `roughness_override`,
  `bump_scale`, `emissive_factor`, `emissive_threshold`, `default_radiance`;
- switches: `kind` (REGULAR, CHROME, GLASS, WATER, LAVA, SKY, SLIME, INVISIBLE, SCREEN,
  CAMERA), `is_light`, `light_styles`, `bsp_radiance`, `synth_emissive`.

The editor:
- Opens from the material browser or the selected face. It shows the entry for that texture
  name, or a new one from the `.wal` and any `_n` / `_light` images found beside it.
- Lets you pick images through the game file system and edit factors with sliders, kind and
  switches with lists.
- **Live preview:** each change re-applies the material in the PT viewport (Phase 4) without
  rebuilding the world. Accumulation restarts.
- Writes a `.mat` file in the mod's `materials/` folder, never into `baseq2.mat`. It keeps
  the entry order and comments, and later files override earlier ones as in the game.
- Needs from q2pt: an API call that sets one material's attributes and images at run time
  (Q2RTX's own `mat` console command already does this in the game).
- A preview sphere or cube beside the 3D view, for checking a material away from the map.

### Phase 5: polish
- A render-scale slider, plus FSR (Q2RTX already ships it) to keep large maps responsive.
- Physical sky and sun from worldspawn keys.
- "Render still" to PNG at high sample counts.
- macOS:
  - TrenchBroom's GL view and a Vulkan image cannot share memory through MoltenVK.
  - Use readback there, or later a Metal path beside the Metal work in Torque3D.

## Risks and choices
- **Licences:**
  - Q2RTX is GPL-2.0-or-later, TrenchBroom is GPL-3.0-or-later.
  - Linking `libq2pt` into TrenchBroom is allowed, and the combined program is GPL-3.
  - Keep the Q2RTX copyright headers and add ours on new and changed files.
- **Interop:** TrenchBroom uses a shared GL 2.1 context. The memory-object extensions need a
  context new enough to expose them (NVIDIA and Mesa do on 2.1 compatibility contexts; check
  in Phase 0).
- **No upstream PRs** to TrenchBroom or NVIDIA. Both forks develop alone.
- **GPU runs:** builds and tests first, then ask before anything renders, as with Torque3D.

## The user's piece
True moving PT lights and fog. This plan gives it:
- entity definitions and live editing in TrenchBroom (Phases 1–2);
- the transport to Q2RTX (Phase 2);
- the `pt_set_lights` / `pt_set_fog` slot in the renderer library, with the old fixed arrays
  moved behind it (Phase 3).

Update 2026-12-20: the user gave their design, "N&C RT Light"
(/home/om1/Downloads/N&C RT Light.pdf), and asked us to write the shader branches. Their lights
use the game's 32 dynamic-light slots; the shader picks the form by type in
`sample_dynamic_lights`. Spheres and spots use Q2RTX's irradiance (no N.L); only directional
lights use |N.L|. The fog is Q2RTX's `fog_volume`.

## Status (2026-12-20)

Both forks work on the branch `pt-upgrade`, pushed to the OmegaMinus1 forks.

**Phase 0: done.**
- Both repos build.
- All 449 TrenchBroom unit tests pass.
- Q2RTX has its media packs and the shareware data.
- ericw-tools 2.0.0-alpha11 is in /home/om1/tools/ericw-tools.
- The test map /home/om1/tools/q2maps/tbtest.map compiles, and the dedicated server loads it.
- GPU checks passed on 2026-12-20 (RTX 5060, driver 620.73.04):
  - Q2RTX renders tbtest path traced, and its fog_volume shows in game.
  - A Vulkan image cleared to a known colour reads back exactly in an OpenGL 2.1
    compatibility context through GL_EXT_memory_object_fd, with matching device UUIDs.
    Phase 4 can show the path-traced picture inside the GL view.

**Phase 1: mostly done.** In TrenchBroom:
- A game config can list several package formats (`"packageformat": [ ... ]`).
- A material can show a replacement image at the size of the texture it replaces
  (`"materials": { "replacements": [".tga", ".png"] }`), so Q2RTX's high-res .tga files
  appear with the .wal texture coordinates.
- New game folder at app/TrenchBroom/resources/games/Q2RTX:
  - the game config, with .pak and .pkz packages and .tga/.png replacements;
  - Q2RTX.fgd, which includes Quake2.fgd and adds `fog_volume`;
  - three compile profiles (qbsp -q2bsp -q2rtx, vis, optional light, copy, launch);
  - a Q2RTX engine profile.
- Checked against the real /home/om1/Q2RTX/baseq2: 303 materials load, and e1u1/metal1_1
  shows 256×256 Q2RTX pixels at its 64×64 .wal size.

In Q2RTX:
- `fog_volume` brush entities fill the fog volumes when a map loads (fog.c,
  `vkpt_fog_load_from_bsp`). Map configs can still override them.
- The game removes `fog_volume` quietly.
- Tested by running the loader on the compiled test map.

Done since:
- faces with the light surface flag draw full-bright in the GL view (an `emissive` tag
  attribute in the game config).
- N&C RT Light keys are read from `light` entities for the path-traced view (Phase 4).
  The keys' entity definitions are the user's own and are not in Q2RTX.fgd yet.

**Phase 3: mostly done.**
- Q2RTX's path tracer builds as its own static library, `q2pt`, which the game links. The game
  binary is byte-identical with and without the library work.
- A second build, `q2pt_lib`, runs with no window and no Quake II client: host callbacks for
  output and files, engine errors returned as error codes.
- Working through the API (/home/om1/Q2RTX/inc/q2pt/q2pt.h), all tested on the RTX 5060 with
  q2pt_worldtest:
  - `q2pt_create` / `q2pt_destroy` / `q2pt_resize`, with the .mat files to load;
  - `q2pt_set_world` from triangle meshes, with no BSP file (one cluster that sees itself);
  - `q2pt_set_materials` (Quake II texture names) and `q2pt_set_material_attribute` (live);
  - `q2pt_set_camera`, `q2pt_reset_accumulation`, `q2pt_render_to_memory` (accumulates while
    the camera stands still);
  - `q2pt_set_lights` (32 moving sphere and spot lights) and `q2pt_set_fog` (8 fog boxes).
- Found: at 640x360 the god rays pass draws bright blocks in a closed room (engine code; see
  /home/om1/Q2RTX/doc/q2pt-dependencies.md).
- Done since, built and checked without the GPU:
  - host light and fog data slots (descriptor set 4, library only);
  - `q2pt_set_instances` (moving models);
  - `q2pt_render` into the host's own image, and a shared image for OpenGL;
  - `q2pt_set_option` (render scale, FSR, sky, sun, god rays, accumulation limit);
  - `libq2pt.so`, which exports only the 21 API calls;
  - N&C RT Light: `DLIGHT_DIRECTIONAL` and the windowed spot
    (`DLIGHT_SPOT_EMISSION_PROFILE_WINDOWED`), as `Q2PT_LIGHT_DIRECTIONAL` and
    `Q2PT_LIGHT_WINDOWED_SPOT`. This touches the game's shaders and light packing: the
    game's own sphere and spot lights keep the same maths, so a game render comparison
    is the check, not the binary.
- The helper functions the user's design names (spot attenuation, falloff, windowing)
  follow the RTXGI sample path tracer's spot light, which the design was built against:
  Frostbite's cone, 1/max(d,1)^2 and a 4th-power window. They sit together at the top of
  the N&C block in shader/light_lists.h.

**Phase 2: replaced.** `q2pt_viewer` and the q2pt link (inc/q2pt/q2pt_link.h) give a
separate path-traced window fed over localhost, without changing the game. The path-traced
view inside TrenchBroom (Phase 4) does the same job in-process, so TrenchBroom does not
send on the link.

**Phase 4: done, checked on the GPU in the app (2026-12-20).** The picture is right
(textured PBR walls and floor, normal maps, fog), edges hide behind solid brushes, and a map
.mat changes the walls. Q2RTX's .tga replacements no longer make walls see-through. Configure with
`-DQ2PT_ROOT=/home/om1/Q2RTX`; View > Path Tracer > Path Traced 3D View.
- `PathTraceScene` turns the map into triangles, materials, fog boxes and N&C lights
  (light styles a–z, custom strings, Hz, loop and ping-pong, target_lighttracker aim).
- `PathTracer` loads libq2pt.so at run time and draws through a shared image, or through
  memory where the driver can't share.
- Edges, entities, selection and tools are drawn over the picture; the faces fill only the
  depth buffer, so they hide behind walls.
- The scene is rebuilt at most every 200 ms while editing.
- Faces whose texture has not loaded yet assume 64x64 and are rebuilt when it loads.
- The map's own `<map>.mat` (beside the map, or `maps/<map>.mat` in the game) loads after
  materials/*.mat and wins.

**Phase 4b: done, not yet tried in the app.** "Edit PBR Material..." in the material
browser opens the editor; its changes show live in the path-traced view and save to
`<mod>/materials/<mod>.mat`. The image browse button also lists the game's images,
inside .pak and .pkz packages too.

**Entity definitions.** Q2RTX.fgd has the N&C RT Light keys on `light` (taken from the
user's own inspector) and `target_lighttracker`; Q2RTX's copy of Quake2.fgd leaves its
`light` out. The colour picker keeps the brightness of `_color` values above 1.

**Phase 5: partly done.** Render scale and Save Still are in View > Path Tracer. Worldspawn
sky/sun keys are left: they need key names.

**Left:** worldspawn sky/sun keys (names), moving brush entities in the view
(`q2pt_set_instances` is there, TrenchBroom doesn't drive it), Windows and macOS, and a
a look at the material editor and the entity inspector in the app.

TrenchBroom reads and writes Q2RTX .mat files (`PbrMaterialFile`), keeping comments and
order; baseq2.mat (2,388 materials) round-trips byte for byte.
