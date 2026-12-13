// IN channels of audio at Rack's sample rate through an engine that runs blocks of BLOCK frames
// at 44.1 kHz, giving OUT channels back: StereoBlocks (src/StereoBlocks.hpp) for any channel
// counts. The input is converted with Rack's Speex resampler into a FIFO, each full block is
// handed to the engine (planar), and the result is converted back. The output waits (silent)
// until a block and a chunk of margin are ready, so it does not run dry between blocks.
#pragma once
#include <rack.hpp>
#include <cmath>
#include <cstring>

namespace orbblocks {

using namespace rack;

template <int IN, int OUT>
struct MultiBlocks {
	static const int BLOCK = 64;
	static const int RATE = 44100;
	static const int CHUNK = 16;
	static const int FIFO_CAP = 256;
	static const int OUT_CAP = 1024;

	dsp::SampleRateConverter<IN> srcIn;
	dsp::SampleRateConverter<OUT> srcOut;
	float inChunk[IN * CHUNK] = {};
	int inChunkLen = 0;
	float fifo[IN * FIFO_CAP] = {};
	int fifoLen = 0;
	float outBuf[OUT * OUT_CAP] = {};
	int outRead = 0, outLen = 0;
	bool priming = true;
	int primeFrames = CHUNK + 72;

	MultiBlocks() {
		srcIn.setChannels(IN);
		srcOut.setChannels(OUT);
	}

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

	// One frame in, one frame out. `block(in, out)` turns in[IN][BLOCK] into out[OUT][BLOCK] at
	// 44.1 kHz.
	template <typename F>
	void process(const float* in, float* out, F block) {
		for (int c = 0; c < IN; c++)
			inChunk[IN * inChunkLen + c] = std::isfinite(in[c]) ? in[c] : 0.f;
		inChunkLen++;
		if (inChunkLen == CHUNK) {
			int inFrames = CHUNK;
			int outFrames = FIFO_CAP - fifoLen;
			srcIn.process(inChunk, IN, &inFrames, fifo + IN * fifoLen, IN, &outFrames);
			fifoLen += outFrames;
			inChunkLen -= inFrames;
			if (inChunkLen > 0)
				std::memmove(inChunk, inChunk + IN * inFrames, IN * inChunkLen * sizeof(float));
			while (fifoLen >= BLOCK) {
				float bin[IN][BLOCK], bout[OUT][BLOCK];
				for (int i = 0; i < BLOCK; i++)
					for (int c = 0; c < IN; c++)
						bin[c][i] = fifo[IN * i + c];
				fifoLen -= BLOCK;
				std::memmove(fifo, fifo + IN * BLOCK, IN * fifoLen * sizeof(float));
				block(bin, bout);
				float st[OUT * BLOCK];
				for (int i = 0; i < BLOCK; i++)
					for (int c = 0; c < OUT; c++)
						st[OUT * i + c] = bout[c][i];
				if (outRead > 0) {
					std::memmove(outBuf, outBuf + OUT * outRead, OUT * (outLen - outRead) * sizeof(float));
					outLen -= outRead;
					outRead = 0;
				}
				int fin = BLOCK;
				int fout = OUT_CAP - outLen;
				srcOut.process(st, OUT, &fin, outBuf + OUT * outLen, OUT, &fout);
				outLen += fout;
			}
		}

		if (priming && outLen - outRead >= primeFrames)
			priming = false;
		bool have = !priming && outRead < outLen;
		if (!priming && !have)
			priming = true;
		for (int c = 0; c < OUT; c++) {
			float v = have ? outBuf[OUT * outRead + c] : 0.f;
			out[c] = std::isfinite(v) ? v : 0.f;
		}
		if (have)
			outRead++;
	}
};

}  // namespace orbblocks
