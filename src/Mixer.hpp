// ReBirth's mixer: four channels, each with its level, pan, delay send and distortion switch,
// into a stereo master with its level, and the compressor on the master or on one channel; the
// send bus feeds the delay, whose output returns into the master before the compressor and the
// master level. orb-engine's frame/mod.rs (Frame::mixer_update, `sub_10012C14`, and
// Frame::block, `sub_10013444`), operation for operation, with the engine's own distortion and
// compressor (Effects.cpp: one of each, shared as in ReBirth):
//
// - every 16 blocks the update reads the controls: a channel's gains are PAN[level][pan] (the
//   level curve T, cut on the far side of the pan by (pan-64)^2/32 steps), its send gain
//   T[level]*T[send] (or, in Vintage mode, the mean of its two gains times T[send]), its inserts
//   (the distortion where its switch is on, the compressor where it is assigned), the master
//   2*T[master]; then the inserts' own update;
// - every block each channel runs its inserts (distortion, then compressor), adds into the send
//   bus, and its gains move 7 % of the way to their targets (old*0.93 + target*0.07), ramping
//   there over the block in steps every two samples; the delay's return comes in, the
//   compressor runs on the master if assigned there, and the master level does the same
//   smoothing, constant over the block.
//
// Blocks of 64 samples at 44.1 kHz, as in ReBirth: for the same input the result is the
// engine's bit for bit (test/mix_test.cpp). Must be compiled as Effects.cpp is (the Makefile's
// strict floating-point flags).
#pragma once

#include "Effects.hpp"
#include "EffectsTables.hpp"

#include <cstdint>
#include <cstring>

namespace orbmix {

const int CHANNELS = 4;
const int BLOCK = orbfx::BLOCK;
const uint32_t UPDATE_PERIOD = 16;
// the block counter's constructor value (frame COUNTER_INIT)
const uint32_t COUNTER_INIT = 10;
const int METER_STEP = 23;

// the compressor's place (the mixer device's comp id)
enum { COMP_OFF = 0, COMP_MASTER = 1, COMP_CHANNEL1 = 2 };

// the constants of the mixer block and update (frame/mod.rs)
const double KEEP = 0.93;  // 0x3FEDC28F5C28F5C3
const double TAKE = 0.07;  // 0x3FB1EB851EB851EC
const double RAMP = 1.0 / 32.0;
const double VINTAGE_SEND = 0.5;
const double MASTER_SCALE = 2.0;
const float METER_DECAY = 0.92f;  // 0x3F6B851F
const double METER_SCALE = 127.0;

inline float fbits(uint32_t b) {
	float f;
	std::memcpy(&f, &b, sizeof f);
	return f;
}
inline uint32_t bitsOf(float f) {
	uint32_t b;
	std::memcpy(&b, &f, sizeof b);
	return b;
}
inline float guard() {
	return fbits(0x358637BDu);
}
inline float st(double x) {
	return (float) x;
}
inline float absBits(float x) {
	return fbits(bitsOf(x) & 0x7FFFFFFFu);
}
inline float levelT(int i) {
	return fbits(orbfx::LEVEL_BITS[i]);
}

// PAN[a][b] (tables/mod.rs pan_table): the far side is cut by (b-64)^2 >> 5 steps
inline void panGains(int a, int b, float* l, float* r) {
	int d = b - 64;
	int q = (d * d) >> 5;
	int cut = a - q;
	cut = cut < 0 ? 0 : cut > 127 ? 127 : cut;
	*l = levelT(d > 0 ? cut : a);
	*r = levelT(d < 0 ? cut : a);
}

inline uint8_t meterByte(double x, bool full) {
	return full ? 0x7F : (uint8_t) (int64_t) (x * METER_SCALE);
}

struct Channel {
	// the controls (the mixer device's channel block), 0..127
	uint8_t level = 100, pan = 64, send = 0;
	bool enabled = true, dist = false;

	// the channel's state (frame ChannelState)
	float targetL, targetR, gainL, gainR, sendGain;
	float peak = 0.f;
	uint8_t meter = 0;
	bool routeDist = false, routeComp = false;

	Channel() {
		float g = guard();
		targetL = targetR = gainL = gainR = sendGain = g;
	}
};

struct Mixer {
	Channel ch[CHANNELS];
	uint8_t master = 100;
	uint8_t compId = COMP_OFF;
	bool vintage = false;
	orbfx::Distortion dist;
	orbfx::Compressor comp;

	uint32_t counter = COUNTER_INIT;
	int meterIndex = 0;
	float masterTarget = 1.f, masterGain = 1.f;
	bool masterComp = false;
	float masterPeak[2] = {0.f, 0.f};
	uint8_t masterMeter[2] = {0, 0};
	float sendBus[BLOCK];

	Mixer() {
		for (int i = 0; i < BLOCK; i++)
			sendBus[i] = guard();
		// the song ctor's one mixer update
		update();
	}

	// The mixer update (Frame::mixer_update).
	void update() {
		float g = guard();
		for (int c = 0; c < CHANNELS; c++) {
			Channel& h = ch[c];
			int lev = h.enabled ? h.level : 0;
			float pl, pr;
			panGains(lev, h.pan, &pl, &pr);
			h.targetL = st((double) g + (double) pl);
			h.targetR = st((double) g + (double) pr);
			double ts = (double) levelT(h.send);
			if (!vintage)
				h.sendGain = st((double) levelT(lev) * ts + (double) g);
			else
				h.sendGain = st(((double) pl + (double) pr) * ts * VINTAGE_SEND + (double) g);
			double m = (double) levelT(lev) * (double) h.peak;
			h.meter = meterByte(m, m > 1.0);
			h.peak = st((double) h.peak * (double) METER_DECAY);
			h.routeDist = h.dist;
			h.routeComp = compId == c + COMP_CHANNEL1;
		}
		dist.update();
		comp.update();
		masterTarget = st(MASTER_SCALE * (double) levelT(master) + (double) g);
		masterComp = compId == COMP_MASTER;
		for (int k = 0; k < 2; k++) {
			float pk = masterPeak[k];
			if ((int32_t) bitsOf(pk) > (int32_t) bitsOf(1.f)) {
				masterPeak[k] = 1.f;
				masterMeter[k] = 0x7F;
			}
			else {
				masterMeter[k] = meterByte((double) pk, false);
			}
		}
		for (int k = 0; k < 2; k++)
			masterPeak[k] = st((double) masterPeak[k] * (double) METER_DECAY);
	}

	// One block (Frame::block): the channels' inputs and the delay's return (in the engine's
	// full scale) into the master, and the send bus the delay reads.
	void block(const float in[CHANNELS][BLOCK], const float retL[BLOCK], const float retR[BLOCK], float l[BLOCK],
		float r[BLOCK], float send[BLOCK]) {
		if ((counter & (UPDATE_PERIOD - 1)) == 0)
			update();
		counter++;
		meterIndex = (meterIndex + METER_STEP) & (BLOCK - 1);
		int mi = meterIndex;
		orbfx::Context ctx = {mi, 0};
		float g = guard();
		for (int i = 0; i < BLOCK; i++)
			l[i] = r[i] = g;
		for (int c = 0; c < CHANNELS; c++) {
			Channel& h = ch[c];
			float bus[BLOCK];
			std::memcpy(bus, in[c], sizeof bus);
			if (h.routeDist)
				dist.process(bus, ctx);
			if (h.routeComp)
				comp.process(bus, ctx);
			float v = absBits(bus[mi]);
			if (v > h.peak)
				h.peak = v;
			double sg = h.sendGain;
			for (int i = 0; i < BLOCK; i++)
				sendBus[i] = st((double) bus[i] * sg + (double) sendBus[i]);
			double oldL = h.gainL, oldR = h.gainR;
			double newL = oldL * KEEP + (double) h.targetL * TAKE;
			double newR = oldR * KEEP + (double) h.targetR * TAKE;
			h.gainL = st(newL);
			h.gainR = st(newR);
			double dl = (newL - oldL) * RAMP;
			double dr = (newR - oldR) * RAMP;
			double gl = oldL, gr = oldR;
			for (int i = 0; i < BLOCK; i += 2) {
				for (int j = i; j < i + 2; j++) {
					double b = bus[j];
					l[j] = st(b * gl + (double) l[j]);
					r[j] = st(b * gr + (double) r[j]);
				}
				gl += dl;
				gr += dr;
			}
		}
		// the send effect: the send bus goes out, its return comes in, the bus is refilled
		for (int i = 0; i < BLOCK; i++) {
			send[i] = sendBus[i];
			l[i] = st((double) l[i] + (double) retL[i]);
			r[i] = st((double) r[i] + (double) retR[i]);
			sendBus[i] = g;
		}
		if (masterComp)
			comp.processStereo(l, r, ctx);
		double m = (double) masterGain * KEEP + (double) masterTarget * TAKE;
		masterGain = st(m);
		for (int i = 0; i < BLOCK; i++) {
			l[i] = st((double) l[i] * m);
			r[i] = st((double) r[i] * m);
		}
		float vl = absBits(l[mi]), vr = absBits(r[mi]);
		if (vl > masterPeak[0])
			masterPeak[0] = vl;
		if (vr > masterPeak[1])
			masterPeak[1] = vr;
	}
};

}  // namespace orbmix
