/* RSX_QUERY_INPASS: model of the occlusion query / render pass protocol in VKDraw.cpp emit_geometry,
 * vk::end_renderpass_raw, query_pool_manager::allocate_query and VKGSRender::begin/end_occlusion_query, in command order.
 * Random reports, draws with pass switches, pass ends by barriers/uploads, pool rollovers (allocate_query ends an open
 * pass) and flushes. Checks for the in-pass path:
 *   - Vulkan scope: a query begun inside a render pass ends inside that same pass (none begins outside one);
 *   - every draw recorded while a report is active is inside exactly one of the report's queries;
 *   - each report's draw count equals the strict path's (queries begun and ended outside passes).
 * Also checks that the 3bdba86 ordering (load flag sampled before the pass switch) misses the first draw after a
 * pass switch inside a report, so the test sees that case, plus the fixed scenario: a report spanning a pass switch
 * with its last draw in the new pass.
 * Build: clang-cl /nologo /O2 /EHsc /std:c++20 query_inpass_test.cpp */
#include <stdio.h>
#include <stdint.h>
#include <random>
#include <vector>

namespace
{
	enum class mode { strict, inpass_old, inpass };

	struct query { uint32_t report; int begin_pass; uint32_t draws = 0; bool open = true; };

	struct sim
	{
		mode m;
		int pass = -1;              // open pass instance (-1: none)
		int pass_serial = 0;
		uint32_t want_rp = 0;       // render pass the next draw needs (pass/fbo key)
		uint32_t open_rp = 0;       // key of the open pass
		bool load = false, open_q = false;
		bool report_active = false;
		uint32_t report = 0;
		std::vector<query> qs;
		std::vector<uint32_t> report_draws; // draws counted per report
		std::vector<uint32_t> report_total; // draws recorded while each report was active
		uint32_t pool_left = 5;     // allocations before a rollover
		int errors = 0;

		void fail(const char* what)
		{
			if (errors++ < 5) printf("  [%s] %s\n", m == mode::strict ? "strict" : m == mode::inpass ? "inpass" : "inpass_old", what);
		}

		void end_query()
		{
			query& q = qs.back();
			if (m != mode::strict && q.begin_pass != pass) fail("query ended outside the pass it began in");
			if (m == mode::strict && pass != -1) fail("strict query ended inside a pass");
			q.open = false;
			open_q = false;
		}

		void end_renderpass_raw()
		{
			if (pass == -1) return;
			if (m != mode::strict && open_q) { end_query(); load = true; } // the hook
			pass = -1;
		}

		// emergency_query_cleanup + re-arm, as the port sites after a pass end
		void port_site_end_pass()
		{
			end_renderpass_raw();
			if (open_q) { end_query(); load = true; }
		}

		void flush()
		{
			end_renderpass_raw();
			if (open_q) end_query();
			load = report_active; // VKGSRender.cpp: re-arm on the new command buffer
		}

		void begin_query()
		{
			if (m == mode::strict && pass != -1) fail("strict query begun inside a pass");
			if (m != mode::strict && pass == -1) fail("in-pass query begun outside a pass");
			qs.push_back({report, pass});
			load = false;
			open_q = true;
		}

		uint32_t alloc(std::mt19937& rng)
		{
			if (!pool_left) { end_renderpass_raw(); pool_left = 5; } // reset outside a pass
			pool_left--;
			if (rng() % 23 == 0) flush(); // out-of-slots hard sync
			return 1;
		}

		void begin_pass() { pass = ++pass_serial; open_rp = want_rp; }

		void draw(std::mt19937& rng)
		{
			if (m == mode::strict && load)
			{
				alloc(rng);
				if (pass != -1) { end_renderpass_raw(); if (open_q) end_query(); }
				begin_query();
			}
			bool old_load = false;
			if (m == mode::inpass_old && load) { alloc(rng); old_load = true; }
			bool reload = false;
			if (pass == -1 || open_rp != want_rp) { if (pass != -1) end_renderpass_raw(); reload = true; }
			bool inpass_begin = false;
			if (m == mode::inpass && load)
			{
				alloc(rng);
				inpass_begin = true;
				if (!reload && pass == -1) reload = true;
			}
			if (reload) begin_pass();
			if (old_load || inpass_begin) begin_query();
			if (report_active) report_total[report]++;
			if (open_q) qs.back().draws++;
		}

		void begin_report()
		{
			report = (uint32_t)report_total.size();
			report_total.push_back(0);
			report_active = true;
			load = true;
		}

		void end_report()
		{
			if (open_q)
			{
				if (m == mode::strict && pass != -1) end_renderpass_raw();
				end_query();
			}
			load = false;
			report_active = false;
		}

		void finish()
		{
			if (report_active) end_report();
			end_renderpass_raw();
			report_draws.assign(report_total.size(), 0);
			for (const auto& q : qs) report_draws[q.report] += q.draws;
		}
	};

	void run(sim& s, uint32_t seed, int steps)
	{
		std::mt19937 rng(seed), arng(seed * 7 + 1);
		for (int i = 0; i < steps; i++)
		{
			switch (rng() % 10)
			{
			case 0: if (!s.report_active) s.begin_report(); else s.end_report(); break;
			case 1: s.want_rp = rng() % 3; break;                 // next draw targets another pass/fbo
			case 2: if (rng() % 3 == 0) s.port_site_end_pass(); else s.end_renderpass_raw(); break; // barrier / port site
			default: s.draw(arng); break;
			}
		}
		s.finish();
	}

	// One report: draw in pass A, pass switch, last draw in pass B
	bool span_switch(mode m)
	{
		sim s{m};
		std::mt19937 rng(1);
		s.begin_report();
		s.want_rp = 0; s.draw(rng);
		s.want_rp = 1; s.draw(rng);
		s.end_report();
		s.finish();
		return s.errors == 0 && s.report_draws[0] == 2;
	}
}

int main()
{
	int bad = 0;
	if (!span_switch(mode::strict)) { printf("FAIL: strict, report across a pass switch\n"); bad++; }
	if (!span_switch(mode::inpass)) { printf("FAIL: inpass, report across a pass switch (last draw in the new pass)\n"); bad++; }
	if (span_switch(mode::inpass_old)) { printf("FAIL: the 3bdba86 ordering should miss the draw after the switch\n"); bad++; }

	uint64_t draws = 0, reports = 0;
	int old_miss = 0;
	for (uint32_t seed = 1; seed <= 2000; seed++)
	{
		sim st{mode::strict}, ip{mode::inpass}, old{mode::inpass_old};
		run(st, seed, 400); run(ip, seed, 400); run(old, seed, 400);
		if (st.errors || ip.errors) { printf("FAIL seed %u: scope errors strict %d inpass %d\n", seed, st.errors, ip.errors); bad++; continue; }
		for (size_t r = 0; r < st.report_total.size(); r++)
		{
			reports++; draws += st.report_total[r];
			if (st.report_draws[r] != st.report_total[r]) { printf("FAIL seed %u report %zu: strict counted %u of %u draws\n", seed, r, st.report_draws[r], st.report_total[r]); bad++; }
			if (ip.report_draws[r] != st.report_draws[r]) { printf("FAIL seed %u report %zu: inpass %u vs strict %u\n", seed, r, ip.report_draws[r], st.report_draws[r]); bad++; }
			if (old.report_draws[r] != st.report_draws[r]) old_miss++;
		}
		if (bad > 10) break;
	}
	if (!old_miss) { printf("FAIL: the 3bdba86 ordering never diverged (test too weak)\n"); bad++; }
	printf("%llu reports, %llu draws: in-pass counts == strict counts, Vulkan scope OK; 3bdba86 ordering diverged in %d reports\n",
		(unsigned long long)reports, (unsigned long long)draws, old_miss);
	printf(bad ? "FAILED\n" : "PASS\n");
	return bad ? 1 : 0;
}
