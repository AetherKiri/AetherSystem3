#include "mako_ymfm.h"
#include <algorithm>
#include <assert.h>

const int OPNA_CLOCK = 3993600 * 2;

int16_t mixSample(int32_t fm, int32_t ssg) {
	return ymfm::clamp(fm * 2 + ssg / 2, -32768, 32767);
}

MakoYmfm::MakoYmfm(int rate, std::vector<uint8_t> data) :
	MakoFM(std::move(data)),
	sample_rate(rate),
	opna(*this)
{
	opna.set_fidelity(ymfm::OPN_FIDELITY_MIN);
	opna.reset();
}

void MakoYmfm::Process(int16_t* stream, int len) {
	int16_t* buf = stream;

	if (samples_left > len) {
		Generate(buf, len);
		samples_left -= len;
		return;
	}
	if (samples_left > 0) {
		Generate(buf, samples_left);
		buf += samples_left * 2;
		len -= samples_left;
		samples_left = 0;
	}
	while (len > 0) {
		MainLoop();
		int t = static_cast<int>(GetTime());
		int dt = t - last_sync;
		last_sync = t;
		int samples = sample_rate * dt / 1000;
		if (samples > len) {
			samples_left = samples - len;
			samples = len;
		}
		Generate(buf, samples);
		buf += samples * 2;
		len -= samples;
	}
}

void MakoYmfm::SetReg(RegType type, uint8_t addr, uint8_t val) {
	uint8_t port = type == OPNA_SLAVE ? 2 : 0;
	queue.push({port, addr, val});
}

void MakoYmfm::Generate(int16_t* buf, int samples) {
	const emulated_time output_step = 0x100000000ull / sample_rate;
	const emulated_time opna_step   = 0x100000000ull / opna.sample_rate(OPNA_CLOCK);
	ymfm::ym2608::output_data batch[64];

	int i = 0;
	while (i < samples) {
		if (!queue.empty()) {
			ymfm::ym2608::output_data opna_output;
			assert(opna_pos <= output_pos);
			while (opna_pos <= output_pos) {
				if (!queue.empty()) {
					auto w = queue.front();
					opna.write(w.port, w.addr);
					opna.write(w.port + 1, w.val);
					queue.pop();
				}
				opna.generate(&opna_output);
				opna_pos += opna_step;
			}
			buf[i * 2] = mixSample(opna_output.data[0], opna_output.data[2]);
			buf[i * 2 + 1] = mixSample(opna_output.data[1], opna_output.data[2]);
			output_pos += output_step;
			i++;
			continue;
		}
		assert(opna_pos <= output_pos);
		int out_count = 0;
		int opna_count = 0;
		uint8_t sample_idx[64];
		emulated_time sim_out = output_pos;
		emulated_time sim_opna = opna_pos;
		while (i + out_count < samples && out_count < 64) {
			int needed = 0;
			emulated_time next_opna = sim_opna;
			while (next_opna <= sim_out) {
				next_opna += opna_step;
				needed++;
			}
			if (needed == 0 || opna_count + needed > 64)
				break;
			sim_opna = next_opna;
			opna_count += needed;
			sample_idx[out_count] = static_cast<uint8_t>(opna_count - 1);
			sim_out += output_step;
			out_count++;
		}
		if (out_count > 0) {
			opna.generate(batch, opna_count);
			opna_pos += static_cast<emulated_time>(opna_count) * opna_step;
			for (int k = 0; k < out_count; k++) {
				const auto& o = batch[sample_idx[k]];
				buf[(i + k) * 2] = mixSample(o.data[0], o.data[2]);
				buf[(i + k) * 2 + 1] = mixSample(o.data[1], o.data[2]);
			}
			output_pos = sim_out;
			i += out_count;
		} else {
			ymfm::ym2608::output_data opna_output = {};
			while (opna_pos <= output_pos) {
				opna.generate(&opna_output);
				opna_pos += opna_step;
			}
			buf[i * 2] = mixSample(opna_output.data[0], opna_output.data[2]);
			buf[i * 2 + 1] = mixSample(opna_output.data[1], opna_output.data[2]);
			output_pos += output_step;
			i++;
		}
	}
}

void MakoYmfm::get_mark(int* mark, int* loop) {
	*mark = GetMark();
	*loop = Looped() ? 1 : 0;
}
