#pragma once
#include "miniaudio.h"

// Compile-time platform audio backend selection.
//
// Player outputs audio directly through miniaudio using the platform backend
// selected here (see player.h), and ma_decoder handles in-process decoding
// for formats miniaudio supports directly.
//
//   Linux   -> PulseAudio/ALSA (PipeWire intercepts both via its
//              pipewire-pulse / pipewire-alsa compatibility shims — there
//              is no separate native "pipewire" backend in miniaudio)
//   Windows -> WASAPI
//   Android -> OpenSL ES
namespace muisc {

// Initializes a ma_context using the platform-appropriate backend list.
// Returns true on success. Caller owns `out_context` and must call
// ma_context_uninit() on it when done.
bool init_platform_audio_context(ma_context& out_context);

const char* platform_backend_name();

} // namespace muisc
