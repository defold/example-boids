# Defold Boids

Two schools of 50,000 fish follow moving targets and dodge a shark. A C++ native extension updates the fish in Defold’s [datastore](https://github.com/defold/defold/blob/875587f10c311f2a4692c4faa86bc62f4e5a8759/engine/datastore/README.md). Each fish is a game object with an instanced model.

![Gold and silver fish swimming above the reef as a shark passes below](docs/boids.png)

## Run the example

1. Open [game.project](game.project) in Defold.
2. Select **Project → Fetch Libraries** to download the ImGui extension.
3. Select **Project → Build**.

The example uses the experimental datastore API and requires `engine.datastore = 1`. We tested it on macOS with [Defold 1.14.4 from the dev branch](https://github.com/defold/defold/commit/875587f10c311f2a4692c4faa86bc62f4e5a8759). The editor needs a compatible [build server](https://defold.com/manuals/extensions/#the-build-server) to compile the native extensions.

## Controls

Use the **Defold Boids** window to change the population, fish size, speed, steering weights and shark avoidance radius. The window shows live fish counts and the time spent on simulation, game object transforms and the whole frame. **Reset** restarts the motion with your current settings. **Defaults** restores the starting values.

| Control | Action |
| --- | --- |
| Drag / scroll outside the window | Orbit / zoom |
| Space | Pause or resume the simulation and tail animation |
| ↑ / ↓ | Add or remove 5,000 fish per school |
| R | Reset the schools and moving targets |
| C | Toggle cohesion |
| T | Switch between serial execution and the configured workers |
| H | Show or hide the controls |
| Esc | Quit |

In the `[boids]` section of [game.project](game.project), `per_school` sets the starting population of each school (0–50,000) and `workers` sets the worker count (0–16). The defaults are 50,000 fish per school and four workers. Set `workers = 0` for serial execution, `cohesion = 0` to disable cohesion or `hide_ui = 1` to start with the controls hidden.

## How the fish steer

The [simulation](boids/src/boids.cpp) adapts [Craig Reynolds’s Boids](https://www.red3d.com/cwr/boids/). The starting arrangement and spatial grid take inspiration from [Unity’s Boids sample](https://github.com/Unity-Technologies/EntityComponentSystemSamples/blob/master/EntitiesSamples/Assets/Boids/Scripts/BoidSystem.cs). Each school starts on a spherical shell facing outward. The fish swim at 25 world units per second by default.

Each school has its own grid of 8-unit cubes. Every frame the simulation adds each fish’s position and heading to its cell once. The steering jobs then read those totals and update separate ranges of fish.

- **Alignment** turns fish toward the mean heading in their cell. Small differences produce small turns so that neighbors can still move past one another.
- **Cohesion** draws each fish toward the average position of the other fish in its cell and the 26 surrounding cells. At the edge of a school, a fish in a sparse cell can turn more sharply toward nearby schoolmates. This extra turn fades as its cell fills.
- **Separation** uses a second grid with cells one separation radius wide. Every schoolmate inside the radius contributes to repulsion, which falls linearly to zero at the boundary. The default radius is 1 world unit. Changing the rendered fish size leaves this distance unchanged.
- **Target attraction** draws fish toward the target nearest their cell’s center. The two targets follow 50-second paths.
- **Shark avoidance** takes priority when the center of a cell’s fish enters the avoidance radius. Each fish turns away from the shark. The shark follows a 48-second path, so encounters change over time. Fish also steer up near the seafloor.

The [native extension](boids/src/extension.cpp) applies positions and rotations to game objects on the main thread. The [vertex shader](assets/underwater.vp) uses the simulation clock to animate the tails, so pausing also stops the animation.

## Command line

On Apple Silicon macOS, the [build helper](tools/build.py) uses Python 3, Java and a [matching Bob JAR](https://d.defold.com/archive/alpha/875587f10c311f2a4692c4faa86bc62f4e5a8759/bob/bob.jar).

```sh
python3 tools/build.py build --bob /path/to/bob.jar
python3 tools/build.py run
```

To format the C++ sources, run Uncrustify 0.83.0 from the project root using [Defold’s configuration](.uncrustify.cfg).

```sh
uncrustify -c .uncrustify.cfg -l CPP --replace --no-backup boids/src/*.cpp boids/src/*.h
```

## Licenses and credits

The example code and shaders use the [Defold License 1.0](LICENSE.txt).

The control window uses [Defold’s ImGui extension 3.1.1](https://github.com/defold/extension-imgui/tree/3.1.1) ([MIT license](docs/extension-imgui-license.md)). It includes [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut ([MIT license](docs/dear-imgui-license.txt)).

[Quaternius](https://quaternius.com/) created all the source models and released them under [CC0 1.0 Universal](https://creativecommons.org/publicdomain/zero/1.0/), a public domain dedication. The artist confirms that no generative AI was used for the [fish](https://quaternius.itch.io/lowpoly-animated-fish) or [nature models](https://quaternius.itch.io/150-lowpoly-nature-models).

| Models in `assets/` | Original models by Quaternius | Sources and notices |
| --- | --- | --- |
| `gold_fish.glb`, `silver_fish.glb`, `shark.glb` | `Fish1.obj`, `Fish2.obj`, `Shark.obj` | [Animated Fish Pack](https://quaternius.com/packs/animatedfish.html) · [Download](https://opengameart.org/content/animated-fish) · [License notice](docs/animated-fish-license.txt) |
| `reef.glb` | `Rock_1.obj`, `Rock_3.obj`, `Rock_5.obj`, `Rock_6.obj`, `Rock_7.obj`, `Grass.obj`, `Plant_1.obj`, `Plant_2.obj`, `Plant_5.obj`, `CommonTree_Dead_3.obj` | [Ultimate Nature Pack](https://quaternius.com/packs/ultimatenature.html) · [Download](https://opengameart.org/content/low-poly-nature-pack-1) · [License notice](docs/ultimate-nature-license.txt) |

The OBJ meshes were converted to GLB with vertex colors. The two schooling fish were simplified for instancing and oriented along +Z. The reef combines scaled and recolored rocks, plants and trees. The tree branches serve as coral, and copies of `Rock_7.obj` form the seafloor and distant water. Each GLB includes its source, artist and license in the asset metadata.
