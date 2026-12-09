/* R2_COND_BATCH: model of VKGSRender::on_begin_conditional_rendering + query_pool_manager::r2_copy_ended, run in
 * command order (the GPU executes the recorded copies in order and WAIT_BIT copies see each query's final value).
 * Random query begin/end/free, evaluations (full single-query, full multi-query, partial, no hardware query, repeated
 * sync tag) and draws. Every draw must read the same predicate word with the batch path as with the old path.
 * Also checks that without the partial-evaluation copy (R2_COND_BATCH as of bbcb700 / a641106) the two paths diverge, so the
 * test sees that case.
 * Build: clang-cl /nologo /O2 /EHsc /std:c++20 cond_batch_test.cpp */
#include <stdio.h>
#include <stdint.h>
#include <random>
#include <vector>

namespace
{
	constexpr uint32_t num_slots = 16;

	struct slot { bool active = false, ended = false, copied = false; uint32_t value = 0; };

	struct gpu
	{
		bool batch_on;
		bool partial_fix;
		slot q[num_slots];
		std::vector<uint32_t> ended_list;
		uint32_t cond0 = 0xDEAD;           // m_cond_render_buffer[0]
		uint32_t batch[num_slots] = {};    // m_r2_cr_batch_buffer
		bool use_batch = false;
		uint32_t offset = 0;

		void end(uint32_t i)
		{
			q[i].ended = true;
			if (batch_on) ended_list.push_back(i);
		}

		void free_slot(uint32_t i) { q[i] = {}; }

		void copy_ended()
		{
			for (uint32_t i : ended_list)
			{
				auto& s = q[i];
				if (!s.active || !s.ended || s.copied) continue;
				s.copied = true;
				batch[i] = s.value;
			}
			ended_list.clear();
		}

		// sources: hardware query indices of each source (front = newest)
		void evaluate(const std::vector<std::vector<uint32_t>>& sources, bool partial)
		{
			const size_t last = partial ? 1 : sources.size();
			uint32_t num = 0;
			for (size_t i = 0; i < last; ++i) num += uint32_t(sources[i].size());

			if (num == 1 && !partial)
			{
				if (batch_on)
				{
					for (size_t i = 0; i < last; ++i)
					{
						if (sources[i].empty()) continue;
						const uint32_t idx = sources[i].front();
						if (!q[idx].copied && !(q[idx].active && q[idx].ended)) break;
						if (!q[idx].copied) copy_ended();
						use_batch = true;
						offset = idx;
						return;
					}
				}
				for (size_t i = 0; i < last; ++i)
				{
					if (sources[i].empty()) continue;
					use_batch = false;
					cond0 = q[sources[i].front()].value;
					return;
				}
			}
			else if (num > 0)
			{
				if (use_batch)
				{
					if (partial && partial_fix) cond0 = batch[offset];
					use_batch = false;
				}
				uint32_t sum = 0;
				for (size_t i = 0; i < last; ++i)
					for (uint32_t idx : sources[i]) sum += q[idx].value;
				cond0 = partial ? cond0 + sum : sum;
			}
		}

		uint32_t draw_reads() const { return use_batch ? batch[offset] : cond0; }
	};

	// Returns the number of draws whose predicate differs between the old path and the batch path.
	uint32_t run(uint32_t seed, bool partial_fix, uint32_t steps)
	{
		gpu old_path{ false, false };
		gpu new_path{ true, partial_fix };
		std::mt19937 rng(seed);
		std::vector<uint32_t> free_list;
		for (uint32_t i = 0; i < num_slots; ++i) free_list.push_back(i);
		std::vector<uint32_t> live; // active slots, oldest first
		uint32_t mismatches = 0;

		for (uint32_t step = 0; step < steps; ++step)
		{
			const uint32_t op = rng() % 10;
			if (op <= 2 && !free_list.empty())
			{
				const uint32_t i = free_list[rng() % free_list.size()];
				std::erase(free_list, i);
				const uint32_t v = rng() % 4 ? rng() % 1000 : 0;
				for (gpu* g : { &old_path, &new_path }) { g->q[i] = {}; g->q[i].active = true; g->q[i].value = v; }
				live.push_back(i);
			}
			else if (op == 3 && !live.empty())
			{
				for (uint32_t i : live)
				{
					if (!old_path.q[i].ended) { old_path.end(i); new_path.end(i); break; }
				}
			}
			else if (op == 4 && !live.empty() && rng() % 2)
			{
				const uint32_t i = live.front();
				if (old_path.q[i].ended)
				{
					live.erase(live.begin());
					old_path.free_slot(i); new_path.free_slot(i);
					free_list.push_back(i);
				}
			}
			else if (op <= 7)
			{
				std::vector<std::vector<uint32_t>> sources(1 + rng() % 3);
				for (auto& s : sources)
				{
					const uint32_t n = rng() % 4 == 0 ? 0 : (rng() % 5 == 0 ? 2 : 1);
					for (uint32_t k = 0; k < n && !live.empty(); ++k) s.push_back(live[rng() % live.size()]);
				}
				const bool partial = rng() % 4 == 0;
				old_path.evaluate(sources, partial);
				new_path.evaluate(sources, partial);
			}
			else
			{
				mismatches += old_path.draw_reads() != new_path.draw_reads();
			}
		}
		return mismatches;
	}
}

int main()
{
	uint32_t bad = 0, unfixed_diverged = 0;
	for (uint32_t seed = 1; seed <= 2000; ++seed)
	{
		const uint32_t m = run(seed, true, 4000);
		if (m && bad++ < 5) printf("seed %u: %u draws read another predicate\n", seed, m);
		unfixed_diverged += run(seed, false, 4000) != 0;
	}

	printf("batch path: %u/2000 seeds differ from the old path; without the partial-evaluation copy: %u/2000\n", bad, unfixed_diverged);
	if (bad || !unfixed_diverged)
	{
		printf("FAIL\n");
		return 1;
	}
	printf("PASS\n");
	return 0;
}
