# Step 12: Audio components

Part of the [game editor roadmap](../GameEditorPlan.md#12-audio-components).

**Done when:** Game1's music and effects come from components, and rapidly repeated sounds cause no stutter or leaks.

## Today

`Audio/Sound.*` opens one PortAudio stream and starts one thread per sound. It reads stereo files only, at the rate of the file, and decodes them whole on the main thread. One `Sound` plays once at a time. The debug filters (echo, high pass, distance) are used by nothing; Game1's music has a low pass.

## Decisions

**1. miniaudio replaces the back end** (chosen by the user over a mixer of our own). One file, `Externals/miniaudio/miniaudio.h` 0.11.26, public domain or MIT-0. It mixes all sounds in one device callback, resamples, reads mono and stereo mp3, wav and flac, places sounds in 3D, loads on its own thread and follows the default output device when that changes. PortAudio, dr_mp3, dr_wav and the filters are removed.

**2. Game code never sees miniaudio.** Only `Src/Audio` includes it, as only `Src/Physics` includes Jolt.

**3. A sound that plays has an id, not an object.** `AudioSystem::Play(file, params)` returns one. An id of a sound that has ended is harmless. Without an audio system (unit tests, tools) every call does nothing.

**4. Files are loaded in the background.** Small files are decoded whole, once, and shared by everything that plays them. Large ones (over 512 KB) are streamed. The files of a level start loading when it starts. When play stops, what is no longer used is forgotten, so a changed file is read again.

**5. Limits.** 64 sounds play at once, and 8 of the same file. One more replaces the oldest that does not loop. So a sound repeated every frame costs a fixed amount, and does not get ever louder.

**6. The groups are fixed:** Effects, Music and Interface, each with a volume, under a master volume. A game sets them, for example from its options.

**7. The Sound component** has a file, volume, pitch, loop, play on start, group, low pass, and 3D with a distance where it begins to fade and one where it is silent. The fade is linear, so the second distance is exactly how far it can be heard. Game code calls `SoundSystem::Play(context, entity)`; again while it plays gives a second one on top, except for a looping sound, which starts over.

**8. The listener is the active camera,** or an entity with a Listener component. In a 2D level depth does not count.

**9. Sounds belong to the game that plays.** Pause pauses them all where they are, Stop and a new level end them. The editor's preview is not part of the game.

**10. `-noSound`, and a computer without an output, use miniaudio's null device:** everything runs in real time, silently. Tests render to memory instead, faster than real time.

## Work

1. `Audio/AudioSystem.*` on miniaudio. Remove the old files and PortAudio.
2. `SoundComponent`, `ListenerComponent`, `Audio/SoundSystem.*`; pause and stop in `SceneManager`; `audio.*` remote commands.
3. Game1: a Music entity and a Sound on the player. The old Game1 uses the new calls.
4. Editor: a play button at sound files, icons and ranges in the Canvas, mute in the Game window.
5. Tests, rendered to memory: levels, loop, groups, pause, panning and distance, limits, bad files, 10000 short sounds.

## Not in this step

Volumes saved for the player, reverb and other effects, occlusion, music that goes on across levels or cross-fades, random variations, ogg files.
