/* RSX_SPLIT2_STEAL: VKSplit2.h with the joining thread claiming jobs the worker has not started. Random bursts of kicks
 * (relocated and full copies, bursts longer than the ring to hit the ring-full wait), joins after each burst, then the
 * source constants change (as an nv4097 transform-constant write would after its join). Every destination must hold the
 * bytes of its own draw, 'done' must stay monotonic and reach head at each join, and a foreign j_unmap join on another
 * thread must only return once every job up to its head snapshot is finished. Runs with RSX_SPLIT2=2 (validate).
 * Build: clang-cl /nologo /O2 /EHsc /std:c++20 /I ..\..\ps3recomp\third_party\rpcs3\rpcs3\Emu\RSX\VK split2_steal_test.cpp */
#include "VKSplit2.h"
#include <stdio.h>
#include <random>
#include <vector>

int main(int argc, char** argv)
{
	_putenv("RSX_SPLIT2=2");
	_putenv("RSX_SPLIT2_STEAL=1");
	static char spin[64];
	snprintf(spin, sizeof(spin), "RSX_SPLIT2_SPIN_US=%s", argc > 1 ? argv[1] : "20"); // 0: the worker sleeps at once, joins steal more
	_putenv(spin);
	auto& S = vk::split2::g_s2;
	constexpr size_t cbytes = vk::split2::full_bytes;
	constexpr uint32_t max_burst = 2600; // > ring_size

	std::vector<uint8_t> src(cbytes);
	std::vector<uint8_t> dst(size_t{ max_burst } * cbytes);
	std::vector<std::vector<uint16_t>> ids(max_burst);
	std::vector<uint32_t> counts(max_burst);
	std::mt19937 rng(1234);
	uint64_t errors = 0, jobs = 0;

	std::atomic<bool> stop{ false };
	std::atomic<uint64_t> foreign_bad{ 0 }, foreign_n{ 0 };
	std::thread foreign([&]
	{
		while (!stop.load())
		{
			if (!S.started) { std::this_thread::yield(); continue; }
			const uint32_t target = S.head.load(std::memory_order_acquire);
			vk::split2::join_slow(vk::split2::j_unmap);
			const uint32_t d = S.done.load(std::memory_order_acquire);
			if (static_cast<int32_t>(d - target) < 0) foreign_bad++;
			for (uint32_t k = target - (target > 64 ? 64 : target); k != target; ++k)
				if (static_cast<int32_t>(S.fin[k % vk::split2::ring_size].load() - (k + 1)) < 0) foreign_bad++;
			foreign_n++;
		}
	});

	for (int round = 0; round < 4000; ++round)
	{
		for (auto& b : src) b = static_cast<uint8_t>(rng());
		const uint32_t burst = (round % 50 == 49) ? max_burst : 1 + rng() % 8;
		uint32_t last_done = S.done.load();
		for (uint32_t i = 0; i < burst; ++i)
		{
			uint8_t* d = dst.data() + size_t{ i } * cbytes;
			if (rng() % 5 == 0)
			{
				ids[i].clear();
				counts[i] = 0;
				vk::split2::kick(d, src.data(), nullptr, 0);
			}
			else
			{
				counts[i] = 1 + rng() % 64;
				ids[i].resize(counts[i]);
				for (auto& v : ids[i]) v = static_cast<uint16_t>(rng() % 468);
				vk::split2::kick(d, src.data(), ids[i].data(), counts[i]);
			}
			if (rng() % 3 == 0)
				for (uint32_t n = rng() % 2000; n; --n) vk::split2::cpu_pause(); // let the worker run ahead (Sleep is ~1 ms)
			const uint32_t dn = S.done.load();
			if (static_cast<int32_t>(dn - last_done) < 0) errors++;
			last_done = dn;
		}
		vk::split2::join(vk::split2::j_xform);
		if (S.done.load() != S.local_head || S.claim.load() != S.local_head) errors++;
		for (uint32_t i = 0; i < burst; ++i)
		{
			const uint8_t* d = dst.data() + size_t{ i } * cbytes;
			if (counts[i] == 0)
			{
				if (std::memcmp(d, src.data(), cbytes)) errors++;
			}
			else
			{
				for (uint32_t c = 0; c < counts[i]; ++c)
					if (std::memcmp(d + size_t{ c } * 16, src.data() + size_t{ ids[i][c] } * 16, 16)) { errors++; break; }
			}
		}
		jobs += burst;
	}
	stop = true;
	foreign.join();
	const uint64_t mism = S.mismatches.load();
	printf("jobs %llu, stolen %llu, validated %llu, mismatches %llu, foreign joins %llu (bad %llu), errors %llu\n",
		static_cast<unsigned long long>(jobs), static_cast<unsigned long long>(S.stolen.load()),
		static_cast<unsigned long long>(S.validated.load()), static_cast<unsigned long long>(mism),
		static_cast<unsigned long long>(foreign_n.load()), static_cast<unsigned long long>(foreign_bad.load()),
		static_cast<unsigned long long>(errors));
	const bool ok = !errors && !mism && !foreign_bad && S.stolen.load() && S.validated.load() == jobs;
	printf(ok ? "PASS\n" : "FAIL\n");
	fflush(stdout);
	_exit(ok ? 0 : 1); // the detached worker never exits
}
