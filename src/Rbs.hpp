// The 303 patterns of a ReBirth song file (.rbs), for ORB Bass's sequencer.
//
// Plain C++ without Rack, so test/rbs_test.cpp can test it alone. Two formats share the .rbs
// extension (layouts from OpenRB's docs/song_load.md, sections 4.6 and 12):
// - ReBirth 2.x (RBS 4.x): an IFF file, `CAT ` of kind `RB40`, whose `CAT ` `DEVL` holds the
//   device chunks; the first `303 ` chunk is TB-303 #1, the second TB-303 #2. A 303 chunk is
//   9 parameter bytes, then 32 patterns of 34 bytes: shuffle flag, length, and 16 steps of
//   {note 0..12, flags}: bit 0 slide, 1 accent, 2 up, 3 down, 4 rest (set = rest). In the
//   512-byte `GLOB` chunk, bytes 2..5 are the tempo (BPM * 1000, big-endian) and byte 14 the
//   shuffle amount (0..127, for the patterns with their shuffle flag on).
// - ReBirth 1.x: a Standard MIDI File whose song sysex `F0 00 00 66 ...` decodes (7 bits per
//   byte) to a 16 KB block holding "TinY" at 5. TB-303 j has its device record at 0x100 + 32j
//   (pattern lengths as nibbles from byte 7, minus one) and its pattern area at 352 + 4096j
//   (pattern q's step s is the 4 bytes at 30 + 68q + 4s: note, -, flags, rest). A note above
//   12 is the note an octave lower with up set. The tempo is the u32 at 0x2A (BPM * 1000). The
//   1.x patterns have no shuffle flag, and the song no shuffle amount.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "Sequencer.hpp"

namespace orbrbs {

// ReBirth's song has 32 patterns per 303, as ORB Bass (banks A-D, 8 each).
static_assert(orbseq::PATTERNS == 32, "a ReBirth 303 has 32 patterns");

// What a song sets besides the patterns; -1 when the song does not say.
struct SongInfo {
	int tempo = -1;    // BPM * 1000
	int shuffle = -1;  // 0..127
};

inline uint32_t be32(const uint8_t* p) {
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

// --- ReBirth 2.x (RBS 4.x)

const size_t TB303_CHUNK_SIZE = 9 + 34 * 32;  // 1097

// The bodies of the IFF chunks in data[pos, end): tag, body offset, body size.
struct Chunk {
	char tag[4];
	size_t start;
	size_t size;
};

inline bool readChunks(const std::vector<uint8_t>& data, size_t pos, size_t end, std::vector<Chunk>& out) {
	while (pos < end) {
		if (end - pos < 8)
			return false;
		Chunk c;
		std::memcpy(c.tag, &data[pos], 4);
		c.size = be32(&data[pos + 4]);
		c.start = pos + 8;
		if (c.size > end - c.start)
			return false;
		out.push_back(c);
		pos = c.start + c.size + (c.size & 1);  // an odd chunk has a pad byte
	}
	return true;
}

inline bool isCat(const std::vector<uint8_t>& data, const Chunk& c, const char* kind) {
	return std::memcmp(c.tag, "CAT ", 4) == 0 && c.size >= 4 && std::memcmp(&data[c.start], kind, 4) == 0;
}

inline orbseq::Pattern pattern4x(const uint8_t* r) {
	orbseq::Pattern p;
	p.shuffle = r[0] != 0;
	p.length = r[1] < 1 ? 1 : r[1] > orbseq::STEPS ? orbseq::STEPS : r[1];
	for (int s = 0; s < orbseq::STEPS; s++) {
		uint8_t note = r[2 + 2 * s], fl = r[3 + 2 * s];
		orbseq::Step& st = p.steps[s];
		st.note = note > 12 ? 12 : note;
		st.slide = fl & 1;
		st.accent = fl >> 1 & 1;
		st.up = fl >> 2 & 1;
		st.down = fl >> 3 & 1;
		st.gate = !(fl >> 4 & 1);
	}
	return p;
}

inline bool load4x(const std::vector<uint8_t>& data, int tb, orbseq::Pattern out[32], SongInfo& info,
	std::string& err) {
	std::vector<Chunk> top, items, devs;
	if (!readChunks(data, 0, data.size(), top) || top.size() != 1 || !isCat(data, top[0], "RB40")) {
		err = "not a ReBirth song (no RB40 catalog)";
		return false;
	}
	if (!readChunks(data, top[0].start + 4, top[0].start + top[0].size, items)) {
		err = "the song is damaged";
		return false;
	}
	const Chunk* devl = nullptr;
	for (const Chunk& c : items) {
		if (isCat(data, c, "DEVL"))
			devl = &c;
		if (std::memcmp(c.tag, "GLOB", 4) == 0 && c.size > 14) {
			info.tempo = (int) be32(&data[c.start + 2]);
			info.shuffle = data[c.start + 14] > 127 ? 127 : data[c.start + 14];
		}
	}
	if (!devl || !readChunks(data, devl->start + 4, devl->start + devl->size, devs)) {
		err = "the song has no device list";
		return false;
	}
	int n = 0;
	for (const Chunk& c : devs) {
		if (std::memcmp(c.tag, "303 ", 4) != 0)
			continue;
		if (n++ != tb)
			continue;
		if (c.size < TB303_CHUNK_SIZE) {
			err = "the 303 chunk is too short";
			return false;
		}
		for (int p = 0; p < 32; p++)
			out[p] = pattern4x(&data[c.start + 9 + 34 * p]);
		return true;
	}
	err = "the song has no TB-303 #" + std::to_string(tb + 1);
	return false;
}

// --- ReBirth 1.x (MIDI file)

const size_t BLOCK_LEN = 0x4000;

// The song sysex's decoded block, or false when the file has none.
inline bool decodeBlock1x(const std::vector<uint8_t>& data, std::vector<uint8_t>& block) {
	for (size_t i = 0; i + 1 < data.size(); i++) {
		if (data[i] != 0xF0)
			continue;
		// the sysex length, a variable-length number
		size_t q = i + 1;
		int k = 0;
		while (q < data.size() && (data[q] & 0x80) && k < 4) {
			q++;
			k++;
		}
		q++;
		// after F0: 00 00 66, a non-zero byte, 01, 00, then the 8-byte groups
		if (q + 6 > data.size())
			continue;
		const uint8_t* h = &data[q];
		if (h[0] != 0 || h[1] != 0 || h[2] != 0x66 || h[4] == 0 || h[5] != 1 || h[6] != 0)
			continue;
		size_t src = q + 7;
		block.assign(BLOCK_LEN, 0);
		size_t n = 0;
		for (size_t p = src; n < BLOCK_LEN; p += 8) {
			uint8_t g[8];
			for (int b = 0; b < 8; b++)
				g[b] = p + b < data.size() ? data[p + b] : 0;
			for (int b = 0; b < 7 && n < BLOCK_LEN; b++)
				block[n++] = (uint8_t) (g[b] | ((g[7] & (0x40 >> b)) ? 0x80 : 0));
		}
		if (std::memcmp(&block[5], "TinY", 4) == 0)
			return true;
	}
	return false;
}

inline bool load1x(const std::vector<uint8_t>& data, int tb, orbseq::Pattern out[32], SongInfo& info,
	std::string& err) {
	std::vector<uint8_t> b;
	if (!decodeBlock1x(data, b)) {
		err = "no ReBirth 1.x song data in the MIDI file";
		return false;
	}
	info.tempo = (int) be32(&b[0x2A]);
	const uint8_t* rec = &b[0x100 + 32 * tb];
	const uint8_t* area = &b[352 + 4096 * tb];
	for (int q = 0; q < 32; q++) {
		orbseq::Pattern p;
		uint8_t nib = rec[7 + q / 2];
		p.length = ((q & 1) ? (nib & 15) : (nib >> 4)) + 1;
		p.shuffle = false;
		for (int s = 0; s < orbseq::STEPS; s++) {
			const uint8_t* st = &area[30 + 68 * q + 4 * s];
			uint8_t note = st[0], fl = st[2];
			orbseq::Step& o = p.steps[s];
			o.up = fl >> 2 & 1;
			if (note > 12) {
				note -= 12;
				o.up = 1;
			}
			o.note = note > 12 ? 12 : note;
			o.slide = fl & 1;
			o.accent = fl >> 1 & 1;
			o.down = fl >> 3 & 1;
			o.gate = st[3] == 0;
		}
		out[q] = p;
	}
	return true;
}

// The 32 patterns of TB-303 #(tb + 1) (tb 0 or 1) of a song file's bytes, and in info the
// song's tempo and shuffle amount (a 1.x song has no shuffle amount). Leaves out and info as
// they are and says why in err when the file is not a song.
inline bool loadPatterns(const std::vector<uint8_t>& data, int tb, orbseq::Pattern out[32], SongInfo& info,
	std::string& err) {
	if (tb < 0 || tb > 1) {
		err = "no such TB-303";
		return false;
	}
	orbseq::Pattern tmp[32];
	SongInfo in;
	bool ok;
	if (data.size() >= 4 && std::memcmp(data.data(), "MThd", 4) == 0)
		ok = load1x(data, tb, tmp, in, err);
	else
		ok = load4x(data, tb, tmp, in, err);
	if (ok) {
		for (int p = 0; p < 32; p++)
			out[p] = tmp[p];
		info = in;
	}
	return ok;
}

}  // namespace orbrbs
