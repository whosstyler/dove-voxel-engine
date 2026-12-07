// Procedural audio (stub; implemented by the audio work item).
#include "audio/Audio.h"

struct AudioSystem::Impl
{
    bool muted = false;
};

AudioSystem::AudioSystem() : m(std::make_unique<Impl>()) {}
AudioSystem::~AudioSystem() { Shutdown(); }

bool AudioSystem::Init() { return true; }
void AudioSystem::Update(const World&, const Player&, const ParticleSystem&, const AudioFrame&, float) {}
void AudioSystem::SetMuted(bool muted) { m->muted = muted; }
bool AudioSystem::IsMuted() const { return m->muted; }
void AudioSystem::Shutdown() {}
