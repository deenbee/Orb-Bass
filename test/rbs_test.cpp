// Tests of src/Rbs.hpp. Build and run: sh test/run.sh
//
// With file arguments, loads each song and prints its patterns (both 303s) one line per
// pattern: "file tb pattern shuffle length step...", a step as note/up/down/accent/slide/gate.
#include <cstdio>
#include <vector>

#include "../src/Rbs.hpp"

using namespace orbrbs;

static int failures = 0;

#define CHECK(cond)                                                     \
	do {                                                                \
		if (!(cond)) {                                                  \
			std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                                 \
		}                                                               \
	} while (0)

static void put32(std::vector<uint8_t>& v, uint32_t x) {
	for (int s = 24; s >= 0; s -= 8)
		v.push_back((uint8_t) (x >> s));
}

static std::vector<uint8_t> chunk(const char* tag, const std::vector<uint8_t>& body) {
	std::vector<uint8_t> v(tag, tag + 4);
	put32(v, (uint32_t) body.size());
	v.insert(v.end(), body.begin(), body.end());
	if (body.size() & 1)
		v.push_back(0);
	return v;
}

static std::vector<uint8_t> cat(const char* kind, const std::vector<std::vector<uint8_t>>& children) {
	std::vector<uint8_t> body(kind, kind + 4);
	for (const auto& c : children)
		body.insert(body.end(), c.begin(), c.end());
	return chunk("CAT ", body);
}

// A 4.2 song: 303 #k's pattern p step s has note (p + s + k) % 13; flags of step s are s % 32.
static std::vector<uint8_t> song4x() {
	std::vector<std::vector<uint8_t>> devs;
	devs.push_back(chunk("MIXR", std::vector<uint8_t>(33)));  // odd: a pad byte
	devs.push_back(chunk("DELY", std::vector<uint8_t>(8)));
	for (int k = 0; k < 2; k++) {
		std::vector<uint8_t> b(TB303_CHUNK_SIZE);
		for (int p = 0; p < 32; p++) {
			uint8_t* r = &b[9 + 34 * p];
			r[0] = (uint8_t) (p & 1);
			r[1] = (uint8_t) (p % 16 + 1);
			for (int s = 0; s < 16; s++) {
				r[2 + 2 * s] = (uint8_t) ((p + s + k) % 13);
				r[3 + 2 * s] = (uint8_t) (s % 32);
			}
		}
		devs.push_back(chunk("303 ", b));
	}
	std::vector<uint8_t> glob(512);
	glob[14] = 75;  // the shuffle amount
	glob[2] = 0x00, glob[3] = 0x02, glob[4] = 0x0a, glob[5] = 0xc2;  // the tempo: 133.826 BPM
	return cat("RB40", {chunk("HEAD", std::vector<uint8_t>(256)), chunk("GLOB", glob), cat("DEVL", devs)});
}

static void testSong4x() {
	std::vector<uint8_t> d = song4x();
	for (int k = 0; k < 2; k++) {
		orbseq::Pattern pats[32];
		std::string err;
		SongInfo info;
		CHECK(loadPatterns(d, k, pats, info, err));
		CHECK(info.shuffle == 75);
		CHECK(info.tempo == 133826);
		for (int p = 0; p < 32; p++) {
			CHECK(pats[p].shuffle == (bool) (p & 1));
			CHECK(pats[p].length == p % 16 + 1);
			for (int s = 0; s < 16; s++) {
				const orbseq::Step& st = pats[p].steps[s];
				CHECK(st.note == (p + s + k) % 13);
				CHECK(st.slide == (s & 1));
				CHECK(st.accent == (s >> 1 & 1));
				CHECK(st.up == (s >> 2 & 1));
				CHECK(st.down == (s >> 3 & 1));
				CHECK(st.gate == !(s >> 4 & 1));
			}
		}
	}
}

static void testBadFiles() {
	orbseq::Pattern pats[32];
	pats[3].length = 7;
	std::string err;
	SongInfo info;
	info.shuffle = 99;
	CHECK(!loadPatterns(std::vector<uint8_t>(), 0, pats, info, err));
	CHECK(!err.empty());
	CHECK(!loadPatterns(std::vector<uint8_t>{'M', 'T', 'h', 'd', 0, 0, 0, 6}, 0, pats, info, err));
	std::vector<uint8_t> d = song4x();
	d.resize(d.size() - 100);  // truncated
	CHECK(!loadPatterns(d, 1, pats, info, err));
	CHECK(!loadPatterns(song4x(), 2, pats, info, err));
	CHECK(pats[3].length == 7);  // a failed load leaves the patterns
	CHECK(info.shuffle == 99);
}

static int dump(const char* path) {
	FILE* f = std::fopen(path, "rb");
	if (!f) {
		std::printf("%s: cannot open\n", path);
		return 1;
	}
	std::vector<uint8_t> d;
	uint8_t buf[65536];
	size_t n;
	while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
		d.insert(d.end(), buf, buf + n);
	std::fclose(f);
	for (int k = 0; k < 2; k++) {
		orbseq::Pattern pats[32];
		std::string err;
		SongInfo info;
		if (!loadPatterns(d, k, pats, info, err)) {
			std::printf("%s: %d: %s\n", path, k, err.c_str());
			return 1;
		}
		if (k == 0)
			std::printf("%s shuffle %d tempo %d\n", path, info.shuffle, info.tempo);
		for (int p = 0; p < 32; p++) {
			std::printf("%s %d %d %d %d", path, k, p, (int) pats[p].shuffle, pats[p].length);
			for (int s = 0; s < 16; s++) {
				const orbseq::Step& st = pats[p].steps[s];
				std::printf(" %d/%d/%d/%d/%d/%d", st.note, st.up, st.down, st.accent, st.slide, st.gate);
			}
			std::printf("\n");
		}
	}
	return 0;
}

int main(int argc, char** argv) {
	if (argc > 1) {
		int bad = 0;
		for (int i = 1; i < argc; i++)
			bad += dump(argv[i]);
		return bad ? 1 : 0;
	}
	testSong4x();
	testBadFiles();
	if (failures) {
		std::printf("rbs_test: %d failures\n", failures);
		return 1;
	}
	std::printf("rbs_test: ok\n");
	return 0;
}
