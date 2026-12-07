# IllusionLab 3D

An interactive desktop **C++ and OpenGL** playground for exploring optical illusions and the graphics concepts behind them. Walk through six scenes, find the viewpoint where an illusion works, then change the camera, geometry, projection, lighting, and animation to see how the image changes.

The project uses **OpenGL 3.3 Core**, **GLFW**, **GLAD**, **GLM**, and **Dear ImGui**. Rendering is shader based; this is not a fixed-function OpenGL or freeGLUT project. There is no headset or game engine requirement.

## Scenes

| Scene | What to explore |
| --- | --- |
| Ames room | A forced-perspective room makes equal-sized figures appear very different in size. Use the sweet spot, geometry morph, camera reveal, and measurement tools to compare the apparent image with the true geometry. |
| Penrose triangle | Three bars align as an impossible triangle from one viewpoint. Rotate it or reveal the camera angle to expose the gaps. |
| Ponzo illusion | Converging rails alter the apparent size of equal or adjustable bars. Compare their 3-D lengths with their projected pixel lengths, enable the quiz, and display vanishing points. |
| Rotating trapezoid window | A trapezoid rotating at steady speed can look as if it reverses direction. Adjust its ratio and angular speed. |
| Necker cube | A wireframe cube can flip between depth interpretations. Compare ambiguous orthographic viewing with perspective, lighting, and shadows. |
| 3-D transform demo | Inspect a transformed object and experiment with translation, scale, rotation, and animation. |

## Run

### Windows

Double-click `ilrun.bat`. It configures and builds with CMake, then launches `build/IllusionLab3D.exe`. A working CMake installation and a C++17-capable compiler are required. Visual Studio 2022 is a suitable Windows toolchain.

### CMake

```powershell
cmake -S . -B build
cmake --build build --config Release
```

Launch `build/IllusionLab3D.exe` from the project folder. The dependencies GLFW, GLAD, GLM, and Dear ImGui are included under `external/`; CMake also requires the system OpenGL development libraries. No asset download is needed for the current scenes.

## Controls

| Input | Action |
| --- | --- |
| `W` `A` `S` `D` | Walk around the active scene |
| Hold right mouse button and move mouse | Look around; release to return mouse control to the interface |
| Arrow keys | Look around |
| `Shift` | Walk slowly |
| `Space` / `Ctrl` | Move vertically while fly mode is enabled in the interface |
| `1`–`6` | Select Ames room, Penrose triangle, Ponzo illusion, trapezoid, Necker cube, or transform demo |
| `R` | Return to the scene's recommended viewpoint (when camera control is available) |
| `I` | Toggle illusion geometry mode |
| `M` | Toggle animation |
| `L` | Toggle lighting |
| `C` | Toggle the Ames room ceiling |
| `T` | Cycle colour theme |
| `O` | Cycle light level |
| `P` | Cycle animation speed |
| `B` | Cycle demonstration presets |
| `V` | Restore the default preset |
| `Q` / `E` | Decrease / increase the left Ames figure size |
| `Z` / `X` | Decrease / increase the right Ames figure size |
| `G` | Toggle wireframe |
| `H` | Toggle floor pattern |
| `F` or `F1`–`F3` | Cycle / select arrow-key look speed |
| `[` / `]` or mouse wheel | Decrease / increase field of view |
| `K` | Save a BMP screenshot in the working directory |
| `Esc` | Close the application |

The ImGui control panel also provides scene selection and controls for camera reveal, illusion parameters, projections, matrix inspection, lighting and materials, shadows, stereo, transforms, sound, settings, screenshots, measurement, and the learning guide. Mouse clicks on the scene can place measurement points when the measure tool is enabled.

## Graphics concepts demonstrated

| Topic | Where to see it | Implementation |
| --- | --- | --- |
| Perspective and orthographic projection | Projection selector; Necker cube presets | `src/main.cpp` |
| Oblique projection and shear | Projection selector and oblique controls | `src/main.cpp` |
| Model, view, and projection matrices | Matrix inspector | `src/main.cpp` |
| 3-D translation, rotation, and scaling | Transform demo and scene controls | `src/main.cpp` |
| Forced perspective and projective geometry | Ames room and Penrose triangle | `src/main.cpp` |
| Apparent size, convergence, and vanishing points | Ponzo illusion and vanishing-point overlay | `src/main.cpp` |
| Point and directional lighting; ambient and specular response | Lighting and material controls | `src/main.cpp` shaders and scene state |
| Flat, smooth, and toon-style shading | Shading controls | `src/main.cpp` |
| Planar shadow projection | Scene shadows and shadow controls | `src/main.cpp` |
| Camera placement and field of view | Walk controls, sweet spots, camera reveal | `src/main.cpp` |
| 3-D picking and measurement | Click two points with measure mode enabled | `src/main.cpp` |
| Animation and interactive input | Rotating trapezoid, object rotation, guided tour, controls | `src/main.cpp` |
| Stereo viewing | Red-cyan stereo and eye-separation control | `src/main.cpp` |
| GUI and event-driven interaction | ImGui panel and GLFW input callbacks | `src/main.cpp` |
| Audio feedback | Alignment, reveal, and interface feedback | `src/main.cpp` |

## Useful interface sections

- **Illusion / scene:** choose a scene and tune its parameters.
- **Projection & matrix inspector:** switch projection type and inspect model, view, and projection matrices.
- **Explain & measure:** toggle vanishing-point guides, measure 3-D points, and compare true versus projected lengths.
- **Lighting, shadows & material:** tune light sources, ambient and specular response, shading, fog, and shadow strength.
- **Stereo:** enable red-cyan stereo and adjust eye separation.
- **3-D transform demo:** edit translation, scale, and rotation values.
- **Save / load & screenshot gallery:** save settings to `IllusionLab3D_settings.txt`, reload them, and capture screenshots.
- **Project info & learning guide / Keyboard guide:** see a scene explanation and the built-in key reference.

## Source layout

| Path | Contents |
| --- | --- |
| `src/main.cpp` | Application state, all six scene definitions, rendering and shaders, ImGui interface, input, animation, audio feedback, and screenshot/settings features |
| `src/Camera.cpp` | Standalone camera helper implementation |
| `include/Camera.h` | Camera helper declaration |
| `CMakeLists.txt` | C++17 application and dependency build configuration |
| `ilrun.bat` | Windows configure, build, and launch helper |
| `external/glfw` | GLFW window and input library |
| `external/glad` | OpenGL function loader |
| `external/glm` | OpenGL Mathematics library |
| `external/imgui` | Dear ImGui interface and GLFW/OpenGL backends |

`src/main_room.cpp`, `src/main_litroom.cpp`, `src/main_cube.cpp`, and `src/main_ames_backup.cpp` are earlier standalone/backup scene experiments; they are not part of the CMake application target.

## Notes and limits

- This is a desktop monitor experience. Stereo mode is an optional red-cyan anaglyph view and typically requires red-cyan glasses for the intended colour-filter effect.
- The Ames room and impossible triangle depend on a particular viewpoint. Walking away from that viewpoint is part of the demonstration.
- The 3-D transform scene is a graphics concept demonstration; the project does not claim to implement a complete graphics-course algorithm lab.
- The main renderer requests an OpenGL 3.3 Core context and uses GLSL shaders with GLFW. It does not use fixed-function OpenGL, GLUT, or freeGLUT.
