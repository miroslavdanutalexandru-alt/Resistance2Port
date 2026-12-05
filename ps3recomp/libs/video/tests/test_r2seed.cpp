// Unit test for the shared shader list helpers (third_party/rpcs3/rpcs3/Emu/RSX/port_r2seed.h): entry names, the
// PORTPSD1 seed file and the recorded_pipelines.txt line format.
#include "../../../third_party/rpcs3/rpcs3/Emu/RSX/port_r2seed.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); g_fail = 1; } } while (0)

static void test_names()
{
	CHECK(r2seed::valid_name("1A+2B+3C+4D.bin"));
	CHECK(r2seed::valid_name("FFFFFFFFFFFFFFFF+0+0+0.bin"));
	CHECK(!r2seed::valid_name("1a+2B+3C+4D.bin"));
	CHECK(!r2seed::valid_name("1A+2B+3C.bin"));
	CHECK(!r2seed::valid_name("1A+2B+3C+4D+5E.bin"));
	CHECK(!r2seed::valid_name("1A+2B+3C+4D.bin.tmp"));
	CHECK(!r2seed::valid_name("..\\1A+2B+3C+4D.bin"));
	CHECK(!r2seed::valid_name("11111111111111111+2B+3C+4D.bin"));
	CHECK(r2seed::valid_subdir("pipelines/vulkan/v1.95"));
	CHECK(!r2seed::valid_subdir("pipelines/vulkan/"));
	CHECK(!r2seed::valid_subdir("pipelines/../v1"));
	std::string_view vp, fp;
	CHECK(r2seed::shader_hashes("1A+2B+3C+4D.bin", vp, fp) && vp == "1A" && fp == "2B");
}

static void test_seed_file()
{
	std::vector<r2seed::record> in = { { "1+2+3+4.bin", std::string("\x01\x00\x02", 3) }, { "A+B+C+D.bin", "xyz" } };
	const std::string bytes = r2seed::build_seed("pipelines/vulkan/v1.95", 3, in);
	CHECK(bytes.size() == 48 + 2 * (80 + 3));
	auto s = r2seed::parse_seed(bytes);
	CHECK(s.error.empty());
	CHECK(s.subdir == "pipelines/vulkan/v1.95" && s.record_size == 3);
	CHECK(s.records.size() == 2 && s.records[0].name == "1+2+3+4.bin" && s.records[0].data == in[0].data);
	CHECK(s.records[1].data == "xyz");

	// truncated: the complete records are kept
	s = r2seed::parse_seed(std::string_view(bytes).substr(0, bytes.size() - 1));
	CHECK(!s.error.empty() && s.records.size() == 1);

	// an invalid name is skipped
	std::vector<r2seed::record> bad = { { "..\\evil.bin", "abc" }, { "5+6+7+8.bin", "def" } };
	s = r2seed::parse_seed(r2seed::build_seed("pipelines/vulkan/v1.95", 3, bad));
	CHECK(s.records.size() == 1 && s.bad_names == 1 && s.records[0].name == "5+6+7+8.bin");

	CHECK(!r2seed::parse_seed("PORTPSD2").error.empty());
	CHECK(!r2seed::parse_seed(r2seed::build_seed("../x", 3, in)).error.empty());
	CHECK(!r2seed::parse_seed(r2seed::build_seed("pipelines/vulkan/v1.95", 0, in)).error.empty());
}

static void test_record_line()
{
	const std::string data("\x00\x7f\xff\x10", 4);
	const std::string line = r2seed::record_line("1A+2B+3C+4D.bin", "sp_chicago\tx", "PS", data);
	CHECK(line == "1A+2B+3C+4D.bin\tsp_chicago_x\tPS\t007FFF10\n");
	CHECK(r2seed::record_line("1+2+3+4.bin", "", "C-", "a").find("\tstartup\t") != std::string::npos);

	r2seed::record r;
	std::string level, flags;
	CHECK(r2seed::parse_record_line(line.substr(0, line.size() - 1) + "\r\n", r, level, flags));
	CHECK(r.name == "1A+2B+3C+4D.bin" && r.data == data && level == "sp_chicago_x" && flags == "PS");
	CHECK(r2seed::parse_record_line("1+2+3+4.bin\tl\tC-\tabcd", r, level, flags) && r.data == "\xab\xcd");
	CHECK(!r2seed::parse_record_line("1+2+3+4.bin\tl\tC-", r, level, flags));
	CHECK(!r2seed::parse_record_line("1+2+3+4.bin\tl\tC-\tABC", r, level, flags));
	CHECK(!r2seed::parse_record_line("1+2+3+4.bin\tl\tC-\tZZ", r, level, flags));
	CHECK(!r2seed::parse_record_line("bad\tl\tC-\tAB", r, level, flags));
}

int main()
{
	test_names();
	test_seed_file();
	test_record_line();
	std::printf(g_fail ? "test_r2seed: FAILED\n" : "test_r2seed: all passed\n");
	return g_fail;
}
