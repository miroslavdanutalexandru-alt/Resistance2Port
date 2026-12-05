/* R2_FIFO_DIRECT (shared with R3's RSX_FIFO_DIRECT): port_fifo_direct.h (eligible + apply) and the puller state of FIFO_control::direct_commit
 * against a transliteration of the normal path: FIFO_control::read() / read_unsafe() (atomic fetch, cache hit)
 * and the run_FIFO per-method loop (inline decode, draw-state signals, RSX_METHOD_SAME_SKIP, handler call,
 * state signals). Random method tables and packets (incrementing and non-incrementing, values biased towards
 * the current register values so same-value rewrites are common). For every packet the direct path accepts,
 * registers, latch, dirty flags, method count and puller state must match, and no handler may have done work.
 * Build: clang-cl /nologo /O1 /EHsc /std:c++20 /I ..\..\ps3recomp\third_party\rpcs3\rpcs3\Emu\RSX fifo_direct_test.cpp */
#include "port_fifo_direct.h"
#include <stdio.h>
#include <array>
#include <random>
#include <vector>

using u32 = std::uint32_t;
using u64 = std::uint64_t;
constexpr u32 NREG = 0x10000 / 4;

struct world
{
	std::vector<u32> regs = std::vector<u32>(NREG);
	u32 latch = 0;
	u64 pending = 0, graphics = 0;
	u32 methods = 0, handler_work = 0;
	// puller (FIFO_control members touched by a method packet)
	u32 pos = 0, reg = 0, inc = 0, remaining = 0, cmd = ~0u, next = ~0u;
	bool aborted = false;
	bool same(const world& o) const
	{
		return regs == o.regs && latch == o.latch && pending == o.pending && graphics == o.graphics && methods == o.methods &&
			pos == o.pos && reg == o.reg && inc == o.inc && remaining == o.remaining && cmd == o.cmd && next == o.next && aborted == o.aborted;
	}
};

static std::vector<unsigned char> s_handler(NREG), s_skip(NREG);
static std::vector<u64> s_dss(NREG), s_ss(NREG);

static u32 rd(const std::vector<unsigned char>& mem, u32 addr) { return port_fifo_direct::be32(mem.data() + addr); }

// FIFO_control::read() + read_unsafe() + the run_FIFO do-while, cache always hit, no hooks
static void normal(world& w, const std::vector<unsigned char>& mem)
{
	w.aborted = false;
	w.cmd = rd(mem, w.pos);
	const u32 count = (w.cmd >> 18) & 0x7ff;
	w.next = w.pos + count * 4 + 4;
	if (count > 1)
	{
		w.reg = w.cmd & 0xfffc;
		w.inc = ((w.cmd & 0xe0030003u) == 0x40000000u) ? 0 : 4;
		w.remaining = count - 1;
	}
	w.pos += 4;
	u32 creg = w.cmd & 0xfffc, val = rd(mem, w.pos);
	for (;;)
	{
		w.methods++;
		const u32 r = (creg & 0xffff) >> 2;
		w.latch = w.regs[r];
		w.regs[r] = val;
		const bool changed = w.latch != val;
		if (changed) w.pending |= s_dss[r];
		if (!changed && s_skip[r]) {}
		else if (s_handler[r])
		{
			// a same-skip handler returns at once on value == latch; any other call is work the direct path skipped
			if (!(s_skip[r] && val == w.latch)) w.handler_work++;
		}
		else if (changed) w.graphics |= s_ss[r];

		if (!w.remaining) { w.pos += 4; break; } // read_unsafe() == false
		w.pos += 4;
		val = rd(mem, w.pos);
		w.reg += w.inc;
		w.remaining--;
		creg = w.reg;
	}
}

// run_FIFO's RSX_FIFO_DIRECT block + FIFO_control::direct_commit
static bool direct(world& w, const std::vector<unsigned char>& mem)
{
	const u32 cmd = rd(mem, w.pos), count = (cmd >> 18) & 0x7ff;
	const unsigned char* args = mem.data() + w.pos + 4;
	const auto has_handler = [](u32 r) { return s_handler[r] != 0; };
	const auto same_skip = [](u32 r) { return s_skip[r] != 0; };
	if (!port_fifo_direct::eligible(cmd, count, args, w.regs, has_handler, same_skip)) return false;
	w.methods += port_fifo_direct::apply(cmd, count, args, w.regs, w.latch, has_handler, [&w](u32 r, bool no_handler)
	{
		w.pending |= s_dss[r];
		if (no_handler) w.graphics |= s_ss[r];
	});
	w.aborted = false;
	w.cmd = cmd;
	w.next = w.pos + count * 4 + 4;
	if (count > 1)
	{
		w.inc = ((cmd & 0xe0030003u) == 0x40000000u) ? 0 : 4;
		w.reg = (cmd & 0xfffc) + w.inc * (count - 1);
	}
	w.remaining = 0;
	w.pos += count * 4 + 4;
	return true;
}

int main()
{
	std::mt19937 rng(12345);
	u64 packets = 0, taken = 0, bad = 0;
	for (int round = 0; round < 200; round++)
	{
		const u32 hp = 30 + rng() % 60, sp = rng() % 100; // % of registers with a handler, % of those same-skip
		for (u32 r = 0; r < NREG; r++)
		{
			s_handler[r] = (rng() % 100) < hp;
			s_skip[r] = s_handler[r] && (rng() % 100) < sp;
			s_dss[r] = (rng() % 4) ? 0 : (u64{1} << (rng() % 40));
			s_ss[r] = (rng() % 3) ? 0 : (u64{1} << (rng() % 40));
		}

		world w;
		for (u32 r = 0; r < NREG; r++) w.regs[r] = rng() % 4;
		w.reg = rng(); w.inc = rng() % 2 * 4; w.latch = rng(); // stale values a count == 1 packet must leave alone

		for (int k = 0; k < 2000; k++)
		{
			w.pos = 4 * (rng() % 4); // packet start in the fetched words
			std::vector<unsigned char> mem(w.pos, 0);
			const u32 count = (rng() % 8) ? 1 + rng() % 4 : 1 + rng() % 2047;
			const bool ninc = rng() % 4 == 0;
			const u32 base = (rng() % 16 == 0) ? 0xfffc - 4 * (rng() % 4) : (rng() % 64) * 4; // a few register wraps
			const u32 cmd = (ninc ? 0x40000000u : 0u) | (count << 18) | base;
			auto put = [&mem](u32 v) { for (int s = 24; s >= 0; s -= 8) mem.push_back(static_cast<unsigned char>(v >> s)); };
			put(cmd);
			for (u32 i = 0; i < count; i++)
			{
				const u32 r = port_fifo_direct::reg_at(cmd, i);
				put((rng() % 3) ? w.regs[r] : rng() % 4);
			}

			w.handler_work = 0;
			world a = w, b = w;
			normal(a, mem);
			packets++;
			if (direct(b, mem))
			{
				taken++;
				if (!a.same(b) || a.handler_work)
				{
					if (++bad <= 10) printf("MISMATCH round %d packet %d cmd 0x%08x (work %u)\n", round, k, cmd, a.handler_work);
				}
			}
			w = a;
		}
	}

	printf("%llu packets, %llu taken directly, %llu mismatches\n", (unsigned long long)packets, (unsigned long long)taken, (unsigned long long)bad);
	return bad || !taken ? 1 : 0;
}
