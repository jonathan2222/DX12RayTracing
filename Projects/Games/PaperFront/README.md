# Paper Front (working title)
A first-person shooter set in the First World War. It is told by a grandfather in his study and played inside the drawings of his old book.

This folder is the start of a new game. It has the design brief and the concept art, but no code yet: there is no `premake5.lua` here, so the build skips it. `Projects/Games/Game1` shows what a game project needs.

## The opening
1. A young man visits his grandfather. They go into the study: bookshelves from floor to ceiling, a worn chair, a small table.
2. The grandfather sits down and talks about his past. The young man asks, reluctant but curious, about the Great War.
3. The grandfather hesitates. He takes an old book from the furthest corner of the shelves, sits down again and puts it on the table. He sighs. *"You know, it wasn't all that bad. We were filled with hope and longing... It was a great war they said, so we were eager to be part of it."*
4. While he speaks, the camera moves toward the open book. A picture, hatched by hand, shows a soldier walking to the front lines. The camera goes into the picture and into the soldier, until it sees what he sees.
5. The player takes control. From here on, the whole game looks like the picture.

## The look
| Rule | Value |
|---|---|
| Paper | `#F0D9CA`: warm, aged paper is the light. There are no white highlights on top. |
| Ink | `#0D0B0A`: outlines, hatching, and a thin wash in the shadows |
| Blood | `#850808`, with strokes in `#330000`: the only colour in the drawn world, apart from the health bar |
| The study | Dark brown lamplight, painted, with ink contours and shadow strokes on top |

- **Tone is stroke density.** Light areas have few strokes. Darker areas get crossed strokes, up to five layers, over an ink wash.
- **Strokes follow the form.** They wrap around arms, trees and sandbags, and lie across the ground.
- **Distance loses ink.** Far things fade toward bare paper and thinner outlines.
- **Smoke makes the composition.** Dark smoke against a pale sky is the largest shape in most frames.
- **The display is small.** Health is at the bottom left, ammunition at the bottom right.

The look follows the two reference images `ConceptArt/ConceptArt.png` and `ConceptArt/ConceptArt2.png`.

## Concept art
Open `ConceptArt/index.html` to see everything on one page. `ConceptArt/Images` has the pictures. They are 3D scenes, posed with the engine's own WW1 soldier and drawn stroke by stroke by `ConceptArt/Source/Hatch.cpp`.

To make a picture again (needs Blender 5.3 and Visual Studio), compile `Hatch.cpp` to `Hatch.exe` in a temporary folder, then run this in Git Bash from `ConceptArt/Source`:

```bash
export CONCEPT_TMP='C:\path\to\that\folder'
"/c/Program Files/Blender Foundation/Blender 5.3/blender.exe" -b --python scene_hud.py   # health and ammunition, once
bash run.sh scene_war.py march       # also: shoulder, pov, trench, town, tank, ruin, combat, after
bash run.sh scene_study.py study     # also: question, shelf, book
```

`book` shows the `march` picture on its page: run `draw.py pages` with Blender's Python after `march` and before `book`. Set `CONCEPT_SCALE=40` for a quick preview.
