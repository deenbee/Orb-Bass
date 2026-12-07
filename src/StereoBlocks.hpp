// Stereo audio at Rack's sample rate through an engine that runs blocks of BLOCK frames at
// 44.1 kHz, as ORB FX does it for mono: the input is converted with Rack's Speex resampler into
// a FIFO, each full block is handed to the engine (in place, planar), and the result is
// converted back. The output waits (silent) until a block and a chunk of margin are ready, so
// it does not run dry between blocks.
#pragma once
#include <rack.hpp>
#include <cmath>
#include <cstring>

namespace orbblocks {

using namespace rack;

struct StereoBlocks {
	static const int BLOCK = 64;
	static const int RATE = 44100;
	static const int CHUNK = 16;
	static const int FIFO_CAP = 256;
	static const int OUT_CAP = 1024;

	dsp::SampleRateConverter<2> srcIn, srcOut;
	float inChunk[2 * CHUNK] = {};
	int inChunkLen = 0;
	float fifo[2 * FIFO_CAP] = {};
	int fifoLen = 0;
	float outBuf[2 * OUT_CAP] = {};
	int outRead = 0, outLen = 0;
	bool priming = true;
	int primeFrames = CHUNK + 72;

	void setRate(float sampleRate) {
		int rate = (int) std::round(sampleRate);
		srcIn.setRates(rate, RATE);
		srcOut.setRates(RATE, rate);
		primeFrames = (int) std::ceil(BLOCK * sampleRate / RATE) + CHUNK + 8;
		inChunkLen = 0;
		fifoLen = 0;
		outRead = outLen = 0;
		priming = true;
	}

	// One frame in, one frame out. `block(l, r)` processes BLOCK frames of each channel in place
	// at 44.1 kHz.
	template <typename F>
	void process(float inL, float inR, float* outL, float* outR, F block) {
		inChunk[2 * inChunkLen] = std::isfinite(inL) ? inL : 0.f;
		inChunk[2 * inChunkLen + 1] = std::isfinite(inR) ? inR : 0.f;
		inChunkLen++;
		if (inChunkLen == CHUNK) {
			int inFrames = CHUNK;
			int outFrames = FIFO_CAP - fifoLen;
			srcIn.process(inChunk, 2, &inFrames, fifo + 2 * fifoLen, 2, &outFrames);
			fifoLen += outFrames;
			inChunkLen -= inFrames;
			if (inChunkLen > 0)
				std::memmove(inChunk, inChunk + 2 * inFrames, 2 * inChunkLen * sizeof(float));
			while (fifoLen >= BLOCK) {
				float l[BLOCK], r[BLOCK];
				for (int i = 0; i < BLOCK; i++) {
					l[i] = fifo[2 * i];
					r[i] = fifo[2 * i + 1];
				}
				fifoLen -= BLOCK;
				std::memmove(fifo, fifo + 2 * BLOCK, 2 * fifoLen * sizeof(float));
				block(l, r);
				float st[2 * BLOCK];
				for (int i = 0; i < BLOCK; i++) {
					st[2 * i] = l[i];
					st[2 * i + 1] = r[i];
				}
				if (outRead > 0) {
					std::memmove(outBuf, outBuf + 2 * outRead, 2 * (outLen - outRead) * sizeof(float));
					outLen -= outRead;
					outRead = 0;
				}
				int bin = BLOCK;
				int bout = OUT_CAP - outLen;
				srcOut.process(st, 2, &bin, outBuf + 2 * outLen, 2, &bout);
				outLen += bout;
			}
		}

		float l = 0.f, r = 0.f;
		if (priming && outLen - outRead >= primeFrames)
			priming = false;
		if (!priming) {
			if (outRead < outLen) {
				l = outBuf[2 * outRead];
				r = outBuf[2 * outRead + 1];
				outRead++;
			}
			else {
				priming = true;
			}
		}
		*outL = std::isfinite(l) ? l : 0.f;
		*outR = std::isfinite(r) ? r : 0.f;
	}
};

}  // namespace orbblocks
