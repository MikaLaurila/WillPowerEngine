---
paths:
  - "src/audio/**"
  - "tests/unit/audio/**"
---

# Audio

- **audio** (`audio/audio.h`, miniaudio): sounds are `WPE_ASSET_SOUND` assets decoded to native-rate float PCM; voices (max 64) read them through `ma_audio_buffer` and resample on playback. Music streams through a custom `ma_vfs` over the engine VFS on the mixing thread. Voices hold sound references; finished voices are recycled (and release them) in `wpe_audio_update`. Without a device, `wpe_audio_render` drives the mixer, which is how tests and headless runs work. The bus count is a `#define` because a `_COUNT` enumerator next to a vector union trips clang-tidy's tagged-union check. Buses: master (the engine volume), effects, music, voice (each but master a `ma_sound_group`); only effects follow the time scale. Ducking fades the music group's fader (`wpe__set_ducked`, from the current volume, at least 1 ms), separate from its volume and the tracks' crossfades: on when a ducking voice starts (voice bus or `duck`), off in `wpe_audio_update` once none plays. Music position/seek go through the decoder's frames at its own rate (`ma_sound_get_cursor_in_pcm_frames` reports a pending seek).
