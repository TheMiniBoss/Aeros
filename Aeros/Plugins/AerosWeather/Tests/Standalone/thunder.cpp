// Compile as C++20. An optional output directory receives two mono listening examples.
#include "../../Source/AerosWeather/Private/Core/AerosThunder.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>

using namespace Aeros::Thunder;

static void Write(const std::string& Path, const std::vector<int16_t>& Samples)
{
	std::ofstream Out(Path, std::ios::binary);
	const uint32_t Bytes = uint32_t(Samples.size() * sizeof(int16_t));
	auto Word = [&](uint32_t X) { Out.write(reinterpret_cast<const char*>(&X), 4); };
	Out.write("RIFF", 4); Word(Bytes + 36);
	Out.write("WAVEfmt ", 8); Word(16); Word(0x00010001);
	Word(Rate); Word(2 * Rate); Word(0x00100002);
	Out.write("data", 4); Word(Bytes);
	Out.write(reinterpret_cast<const char*>(Samples.data()), Bytes);
	assert(Out.good());
}

int main(int argc, char** argv)
{
	assert(Travel(0) == 0 && Travel(343) == 1 && Travel(3430) == 10);
	assert(Render({}).empty());
	for (float Range : {450.f, 5000.f})
	{
		FChannel C;
		C.Strokes = {0, 0.063f, 0.171f};
		C.Amplitudes = {1, 0.63f, 0.52f};
		C.Seed = 4242;
		for (int I = 0; I <= 16; ++I)
			C.Metres.push_back(std::hypot(Range, I * 150.f));
		auto PCM = Render(C);
		assert(PCM == Render(C));
		C.Reflection = 0.045f;
		auto Echo = Render(C);
		assert(Echo != PCM && std::equal(PCM.begin(), PCM.begin() + 1000, Echo.begin()));
		C.Reflection = 0.f;
		C.Occluded = true;
		assert(Render(C) != PCM);
		C.Occluded = false;
		C.Seed += 17;
		assert(PCM != Render(C));
		assert(PCM.size() > 4 * Rate && PCM.size() < 15 * Rate);
		double Power = 0, High = 0;
		int Peak = 0;
		for (size_t I = 1; I < PCM.size(); ++I)
		{
			Peak = std::max(Peak, std::abs(int(PCM[I])));
			Power += double(PCM[I]) * PCM[I];
			High += std::pow(double(PCM[I]) - PCM[I - 1], 2);
		}
		assert(Peak > 500 && Peak < 31000 && std::abs(PCM.back()) < 4);
		std::printf("%.0fm delay=%.2fs duration=%.2fs peak=%d rms=%.1f high=%.5f\n",
			Range, Travel(Range), double(PCM.size()) / Rate, Peak, std::sqrt(Power / PCM.size()), High / Power);
		for (auto& V : PCM) V = int16_t(V / (1.f + Range / 3200.f));
		if (argc > 1) Write(std::string(argv[1]) + (Range < 1000 ? "/Tonnerre-450m.wav" : "/Tonnerre-5km.wav"), PCM);
	}
}
