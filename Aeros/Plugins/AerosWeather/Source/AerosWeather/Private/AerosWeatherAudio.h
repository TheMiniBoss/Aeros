// Copyright Aeros. All Rights Reserved.
#pragma once

#include "Sound/SoundWaveProcedural.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundAttenuation.h"
#include "Core/AerosThunder.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"

namespace Aeros::WeatherAudio
{
	constexpr int32 Rate = 16000;

	inline USoundWaveProcedural* Wave(float Duration)
	{
		auto* Sound = NewObject<USoundWaveProcedural>();
		Sound->SetSampleRate(Rate);
		Sound->NumChannels = 1;
		Sound->Duration = Duration;
		return Sound;
	}

	// Retain the noise filters between chunks, independently of the particle RNG.
	inline void StreamRain(USoundWaveProcedural& Sound, FRandomStream& Random, float& Low, float& Drop, float Wind)
	{
		if (Sound.GetAvailableAudioByteCount() >= Rate / 2) return;
		int16 PCM[Rate / 4];
		for (int16& Sample : PCM)
		{
			const float Noise = Random.FRand() * 2.f - 1.f;
			Low += 0.045f * (Noise - Low);
			Drop = FMath::Max(Drop * 0.975f, Noise > 0.995f ? 1.f : 0.f);
			Sample = int16((Noise - Low) * (1650.f + Drop * 4900.f) + Low * (3200.f + 8700.f * Wind));
		}
		Sound.QueueAudio(reinterpret_cast<const uint8*>(PCM), sizeof(PCM));
	}

	inline void PlayThunder(UObject* Context, const FVector& Position, float Volume, const std::vector<int16_t>& PCM)
	{
		if (PCM.empty()) return;
		const float Seconds = float(PCM.size()) / Thunder::Rate;
		USoundWaveProcedural* Sound = Wave(Seconds);
		Sound->SetSampleRate(Thunder::Rate);
		Sound->QueueAudio(reinterpret_cast<const uint8*>(PCM.data()), int32(PCM.size() * sizeof(int16)));
		// Share a voice budget between procedural flashes, even though each wave is unique.
		static TWeakObjectPtr<USoundConcurrency> Budget;
		if (!Budget.IsValid())
		{
			Budget = NewObject<USoundConcurrency>();
			Budget->Concurrency.MaxCount = 6;
			Budget->Concurrency.ResolutionRule = EMaxConcurrentResolutionRule::StopQuietest;
		}
		auto* Spatial = NewObject<USoundAttenuation>();
		Spatial->Attenuation.bSpatialize = true;
		Spatial->Attenuation.bAttenuate = false; // distance gain already applied at arrival
		if (UAudioComponent* Voice = UGameplayStatics::SpawnSoundAtLocation(Context, Sound, Position,
			FRotator::ZeroRotator, Volume, 1.f, 0.f, Spatial, Budget.Get()))
		{
			Voice->StopDelayed(Seconds);
		}
	}
}
