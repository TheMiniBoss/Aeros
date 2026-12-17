// Copyright Aeros. All Rights Reserved.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Aeros::Thunder
{
	constexpr int Rate = 24000;
	constexpr float Speed = 343.f;
	inline float Travel(float Metres) { return Metres / Speed; }

	struct FChannel
	{
		std::vector<float> Metres;
		std::vector<float> Strokes;
		std::vector<float> Amplitudes;
		uint32_t Seed = 1;
		bool InCloud = false;
		bool Occluded = false;
		float Reflection = 0.f;
	};

	// Times are relative to the first arrival. Absolute propagation delay is
	// handled in the world, so no silent buffers are allocated for distant bolts.
	inline std::vector<int16_t> Render(const FChannel& Channel)
	{
		const auto& D = Channel.Metres;
		if (D.empty()) return {};
		const auto Bounds = std::minmax_element(D.begin(), D.end());
		const float Distance = *Bounds.first;
		const float Spread = std::min(8.f, Travel(*Bounds.second - Distance));
		const float Near = (Channel.Occluded ? 0.24f : 1.f) / (1.f + Distance * 0.0007f);
		const float Snap = Near * Near * (Channel.InCloud ? 0.14f : 1.f);
		const int Count = int((4.8f + Spread + 1.8f * (1.f - Near)) * Rate);
		std::vector<float> Excitation(Count);
		uint32_t State = Channel.Seed | 1u;
		auto Noise = [&State]()
		{
			State ^= State << 13;
			State ^= State >> 17;
			State ^= State << 5;
			return float(State >> 8) * (1.f / 8388608.f) - 1.f;
		};
		// Deposit energy along the channel. Delayed, scattered returns fill
		// the spaces between direct arrivals without repeating a fixed echo.
		const float Weight = 1.f / float(D.size());
		for (float M : D)
		{
			const float T = Travel(M - Distance);
			if (T > 8.f) continue;
			const float Gain = (Distance + 1500.f) / (M + 1500.f);
			const float Energy = Weight * Gain * Gain * (1.f + 0.68f * Noise());
			Excitation[int(T * Rate)] += Energy;
			for (int K = 1; K <= 5; ++K)
			{
				const float Lag = (0.08f * K * K + 0.04f) * (1.f + 0.42f * Noise());
				Excitation[int((T + Lag) * Rate)] += Energy * 0.38f / K;
			}
		}

		// Bipolar pressure transient and short, irregular crackle per return stroke.
		std::vector<float> Crack(Count);
		for (size_t K = 0; K < Channel.Strokes.size(); ++K)
		{
			const int Start = int(Channel.Strokes[K] * Rate);
			if (Start < 0 || Start >= Count) continue;
			const float Amp = K < Channel.Amplitudes.size() ? Channel.Amplitudes[K] : 1.f;
			Excitation[Start] += (K == 0 ? 0.16f : 0.048f) * Amp;
			const float Width = 45.f + 26.f * Noise();
			float Tail = Snap * Amp;
			for (int J = 0; J < Rate / 6 && Start + J < Count; ++J)
			{
				const float X = float(J) / Width;
				const float Pulse = X < 1.f ? 1.f - 2.f * X : 0.f;
				Crack[Start + J] += Tail * (Pulse + 0.56f * Noise());
				Tail *= 0.9988f;
			}
		}

		// Cascaded noise bands with distinct attack/decay, no pitched oscillator.
		// The high band loses energy much faster with range than the bass.
		std::vector<int16_t> PCM(Count);
		const int Echo = int(Channel.Reflection * Rate);
		float Reflected = 0.f;
		float Fast = 0, Slow = 0, Body = 0, Swell = 0, Low = 0, Mid = 0, Deep = 0, DC = 0;
		const float Attack = 0.00045f + Near * 0.003f;
		for (int I = 0; I < Count; ++I)
		{
			Fast = Fast * 0.99961f + Excitation[I];
			Slow = Slow * 0.999952f + Excitation[I];
			Body += Attack * (Fast - Body);
			Swell += 0.00026f * (Slow - Swell);
			const float N = Noise();
			Mid += (0.06f + 0.15f * Near) * (N - Mid);
			Low += 0.035f * (Mid - Low);
			Deep += 0.018f * (Low - Deep);
			DC += 0.007f * (Deep - DC);
			const float Boom = (Deep - DC) * 5.8f * std::sqrt(Swell);
			const float Rip = (Low - Deep + Near * (Mid - Low) * 0.48f) * 3.2f * std::sqrt(Body);
			float X = Boom + Rip + Crack[I];
			if (Echo > 1 && I >= Echo)
			{
				Reflected += 0.16f * (float(PCM[I - Echo]) / 31000.f - Reflected);
				X += 0.34f * Reflected;
			}
			const float Fade = std::min(1.f, float(Count - I) / Rate);
			PCM[I] = int16_t(31000.f * Fade * X / (1.f + std::abs(X)));
		}
		return PCM;
	}
}
