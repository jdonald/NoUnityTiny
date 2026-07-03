# NoUnityTiny

A Unity-less Unity project builder: takes a Unity (Project Tiny / DOTS) project
directory and turns it into a playable native Linux executable — no Unity
Editor, no Unity binaries, no Unity license. Everything is parsed and rebuilt
from the raw project files (scene YAML, prefabs, FBX, materials, `.anim`
clips, fonts, particle systems, physics authoring data).

Seven of the [ProjectTinySamples](https://github.com/Unity-Technologies/ProjectTinySamples)
run to a playable standard: **Tiny3D, TinyTime, RuntimeGeometry3D,
TinyPhysics, TinyFactory, TinyAquarium and TinyRacing** (see `showcase/` for
GIFs recorded entirely by this engine).

| | | |
|---|---|---|
| ![Tiny3D](showcase/Tiny3D_nut.gif) | ![TinyTime](showcase/TinyTime_nut.gif) | ![TinyFactory](showcase/TinyFactory_nut.gif) |
| ![TinyAquarium](showcase/TinyAquarium_nut.gif) | ![TinyPhysics](showcase/TinyPhysics_nut.gif) | ![TinyRacing](showcase/TinyRacing_nut.gif) |

## How it works

```
Unity project ──> builder (Python) ──> data bundle ──> nutplayer (C++/OpenGL)
```

**`builder/`** — the asset pipeline. Scans the project's `.meta` files into a
GUID database, parses Unity's multi-document YAML (scenes, prefabs,
materials, animation clips), expands PrefabInstances (including prefab
variants and DOTS SubScenes) with full `m_Modifications` support, converts
FBX models through `tools/meshconv` (assimp), converts textures (Pillow) and
bakes `.anim` curves. Output is an engine-agnostic bundle:
`scenes/*.json`, `models/*.nmesh`, `textures/*.png`, `anims/*.json`,
`fonts/*.ttf`, `app.json`.

A key piece of reverse engineering: Unity references objects inside imported
models by hashed fileIDs. The scheme (verified against the sample data) is

```
fileID = int64( xxHash64( "Type:{ClassName}->{Identification}{index}", seed=0 ) )
```

with `//RootNode` identifying the model prefab root
(see `builder/fileid.py`). Older imports use the explicit
`internalIDToNameTable` from the `.meta`, which is consulted first.

**`runtime/`** — the player. C++17 + OpenGL 3.3 (GLFW window, or EGL
surfaceless for headless rendering), URP-Lit-style shading with PCF shadow
mapping, procedural skybox, fog, GPU skinning, particle systems, screen-space
text (stb_truetype), animation clip playback, and Bullet-backed physics built
from Unity.Physics authoring components. It renders with Unity's conventions
(left-handed world, clockwise front faces, mirrored-instance winding
handled).

**`runtime/games/`** — the per-sample game logic. Project Tiny game code is
C# DOTS systems; since we don't run C#, each sample's systems are ported to
small native modules registered by MonoBehaviour class name (the engine binds
the component data from the scene to them automatically). The engine itself
contains no sample-specific code — `Rotate`, `Animator`, particle emitters,
physics bodies etc. are generic. Porting a new project means porting its
`Systems/*.cs` files into one module, exactly the shape game code has in
Unity itself.

## Building

```sh
sudo apt install g++ make python3-pip libassimp-dev libglfw3-dev libbullet-dev \
     libepoxy-dev libegl1-mesa-dev nlohmann-json3-dev libstb-dev ffmpeg
pip3 install pyyaml xxhash pillow

g++ -O2 -o tools/meshconv/meshconv tools/meshconv/meshconv.cpp -lassimp
make -C runtime -j$(nproc)
```

## Usage

```sh
# 1) build a Unity project into a bundle
python3 builder/build.py /path/to/ProjectTinySamples/Tiny3D

# 2) play it in a window
./runtime/build/nutplayer --data out/Tiny3D/data

# or headless: screenshots and shareable GIFs
./runtime/build/nutplayer --data out/Tiny3D/data --screenshot shot.png --at 5
./runtime/build/nutplayer --data out/Tiny3D/data --record tiny3d.gif --seconds 8 --fps 20 --size 480x320
```

Or use the `./nut` wrapper: `./nut build Tiny3D && ./nut play Tiny3D`.

Per-sample notes:

| Sample | Command | Notes |
|---|---|---|
| Tiny3D | `--data out/Tiny3D/data` | windmill, clouds, waterfall, shadows |
| TinyTime | `--data out/TinyTime/data` | live clock; SPACE toggles day/night; `NUT_TIME_DEMO=1` cycles for GIFs |
| RuntimeGeometry3D | `--data out/RuntimeGeometry3D/data` | drag mouse to draw tubes, C = color, V = size; `NUT_RG_DEMO=1` scripted strokes |
| TinyFactory | `--data out/TinyFactory/data` | robot arms + conveyor animate from Animation.anim |
| TinyAquarium | `--data out/TinyAquarium/data` | WASD/arrows swim the seahorse; fish & bubbles are particles; `NUT_AQ_DEMO=1` |
| TinyPhysics | build with `--scene '8. CharacterPhysics'` | WASD walk Billy, SPACE jump; Bullet physics; `NUT_TP_DEMO=1` |
| TinyRacing | `--data out/TinyRacing/data --scene TinyRacing` | arrows/WASD drive, 3 laps vs 7 AI karts; `NUT_TR_DEMO=1` = AI drives (GIFs) |

## What's supported

- Unity scene/prefab YAML incl. prefab variants, nested prefabs, per-instance
  property modifications, stripped objects, DOTS SubScenes
- Model import via assimp with Unity semantics: axis conversion, unit scale,
  `.meta` material remapping (`externalObjects` + name search), FBX
  **rotation-pivot baking** (nodes re-origined at their pivots the way Unity
  does it, so game code that spins a node's local rotation works), skinned
  meshes, node animations
- Materials: URP Lit / Simple Lit / Unlit subset (base map, normal-map slot,
  metallic/smoothness, emission, alpha clip/blend, cull, render queue)
- Lighting: ambient (flat/trilight), 1 shadowed directional (PCF), additional
  point/spot/directional lights, linear color pipeline, linear/exp/exp2 fog,
  procedural skybox
- Animation: FBX clips, `.anim` clips (position/rotation/euler/scale curves,
  hermite-baked), legacy `Animation`, `Animator` (default clip), TinyAnimation
  with clip selection
- Physics: Unity.Physics authoring (box/capsule/sphere/cylinder/plane/convex/
  mesh shapes, dynamic/kinematic/static, initial velocities) via Bullet
- Particle systems: cone emitters, rate, lifetime/speed/size ranges, prewarm,
  mesh-renderer mode
- UI subset: TextMeshProUGUI screen-space labels with anchors (stb_truetype)
- Capture: PNG screenshots at a given sim time, GIF/MP4 recording via ffmpeg

## Known gaps

- Renderer is an approximation of URP/Tiny: no post-processing, reflections,
  lightmaps or point-light shadows; procedural skybox is approximate
- Only the systems used by the seven target samples are ported; audio, touch
  input and the UI event system are not implemented
- TinyRacing plays the race loop (countdown, AI, laps, ranks, HUD); menus,
  ending podium scene, boost pads and car-vs-car bumping are stubs
- Legacy (pre-2019.3) hashed fileIDs inside model prefabs fall back to the
  prefab root when the `internalIDToNameTable` doesn't list them
```
