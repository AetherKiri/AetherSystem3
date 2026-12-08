#ifdef SYSTEM3_EMBEDDED
#include "embedded.h"
#include <atomic>
#include <algorithm>
#endif
/*
	ALICE SOFT SYSTEM 3 for Win32

	[ MAKO ]
*/

#include <atomic>
#include <stdlib.h>
#include <memory>
#include <string>
#include <vector>
#include <limits.h>
#include "sdl_compat.h"

#include "mako.h"
#include "mako_midi.h"
#include "music_decoder.h"
#include "fm/mako_ymfm.h"
#include "config.h"
#include "dri.h"
#include "game_id.h"

namespace {

// Plays a single BGM file (MP3, OGG, or WAV, chosen by file extension),
// decoding on demand and mixing into the audio callback's output buffer.
class Music {
public:
	// loops: number of times to play; 0 means loop forever.
	Music(const std::string& path, int loops, const SDL_AudioSpec& device_spec)
		: decoder(create_music_decoder(path)), loops_(loops)
	{
		if (!decoder)
			return;
		const SDL_AudioSpec& src_spec = decoder->spec();

		stream = SDL_NewAudioStream(src_spec.format, src_spec.channels, src_spec.freq,
								   device_spec.format, device_spec.channels, device_spec.freq);
		if (!stream) {
			WARNING("SDL_NewAudioStream failed: %s", SDL_GetError());
			return;
		}
		playing = true;
	}

	~Music()
	{
		if (stream)
			SDL_FreeAudioStream(stream);
	}

	bool is_open() const { return stream != nullptr; }
	bool is_playing() const { return playing; }

	// Called from the audio callback.
	void mix(Uint8* out, int len)
	{
		if (!stream || !playing)
			return;

		while (SDL_AudioStreamAvailable(stream) < len && !input_finished)
			decode();

		Uint8* tmp = SDL_stack_alloc(Uint8, len);
		int got = SDL_AudioStreamGet(stream, tmp, len);
		if (got > 0)
			SDL_MixAudioFormat(out, tmp, AUDIO_S16SYS, got, SDL_MIX_MAXVOLUME);
		SDL_stack_free(tmp);
		if (input_finished && SDL_AudioStreamAvailable(stream) <= 0)
			playing = false;
	}

private:
	// Decodes and queues one chunk, handling EOF and decoder errors.
	void decode()
	{
		constexpr int CHUNK_FRAMES = 1024;

		DecodedChunk chunk = decoder->decode(CHUNK_FRAMES);

		if (chunk.frames == 0) {
			if (loops_ && --loops_ == 0) {
				SDL_AudioStreamFlush(stream);
				input_finished = true;
			} else {
				decoder->seek_start();
			}
			return;
		}
		const SDL_AudioSpec& spec = decoder->spec();
		int bytes = chunk.frames * SDL_AUDIO_BITSIZE(spec.format) / 8 * spec.channels;
		if (SDL_AudioStreamPut(stream, chunk.data, bytes) < 0) {
			WARNING("SDL_AudioStreamPut failed: %s", SDL_GetError());
			input_finished = true;
		}
	}

	std::unique_ptr<MusicDecoder> decoder;
	SDL_AudioStream* stream = nullptr;
	int loops_;  // number of times to play, 0 for infinite loop
	bool playing = false;
	bool input_finished = false;
};

const int SAMPLE_RATE = 44100;
#ifdef SYSTEM3_EMBEDDED
std::atomic<int> audio_peak{0};
#endif

#ifdef _WIN32
// Per-game mapping from music numbers to CD tracks.  This is necessary to
// forcibly change the sound device with a menu command.
//
// When the game uses "Z 100+x,y" command, the xth element of the array should
// be y.  The array must be terminated with -1.
const int8_t RANCE41_tracks[] = {2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,1,-1};
const int8_t RANCE42_tracks[] = {2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,1,-1};
const int8_t DPSALL_tracks[] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,4,5,1,2,3,-1};
#endif

SDL_AudioDeviceID g_device;
SDL_AudioSpec g_device_spec;

std::unique_ptr<Music> music;
std::unique_ptr<MakoYmfm> fm;
std::unique_ptr<MAKOMidi> midi;

// PCM (sound effect) playback.  pcm_loops is the number of remaining plays,
// or -1 for an infinite loop.
SDL_AudioStream* pcm_stream;
std::vector<uint8_t> pcm_src;
int pcm_loops;
bool pcm_input_finished;

bool g_audio_paused = false;
std::atomic<bool> g_fm_active{false};
std::atomic<bool> g_music_active{false};
std::atomic<bool> g_music_playing{false};
std::atomic<bool> g_pcm_playing{false};
std::atomic<int> g_fm_mark{0};
std::atomic<int> g_fm_loop{0};

void mix_pcm(Uint8* out, int len)
{
	while (SDL_AudioStreamAvailable(pcm_stream) < len && !pcm_input_finished) {
		if (pcm_loops == 0 || pcm_src.empty()) {
			SDL_AudioStreamFlush(pcm_stream);
			pcm_input_finished = true;
			break;
		}
		if (SDL_AudioStreamPut(pcm_stream, pcm_src.data(), static_cast<int>(pcm_src.size())) < 0) {
			pcm_input_finished = true;
			break;
		}
		if (pcm_loops > 0)
			pcm_loops--;
	}
	Uint8* tmp = SDL_stack_alloc(Uint8, len);
	int got = SDL_AudioStreamGet(pcm_stream, tmp, len);
	if (got > 0)
		SDL_MixAudioFormat(out, tmp, AUDIO_S16SYS, got, SDL_MIX_MAXVOLUME);
	SDL_stack_free(tmp);
}

void audio_callback(void*, Uint8* stream, int len)
{
	if (fm) {
		fm->Process(reinterpret_cast<int16_t*>(stream), len / 4);
		int mark = 0, loop = 0;
		fm->get_mark(&mark, &loop);
		g_fm_mark.store(mark, std::memory_order_relaxed);
		g_fm_loop.store(loop, std::memory_order_relaxed);
	} else {
		SDL_memset(stream, 0, len);
	}
	if (music) {
		music->mix(stream, len);
		g_music_playing.store(music->is_playing(), std::memory_order_relaxed);
	}
	if (pcm_stream) {
		mix_pcm(stream, len);
		g_pcm_playing.store(!pcm_input_finished || SDL_AudioStreamAvailable(pcm_stream) > 0, std::memory_order_relaxed);
	} else {
		g_pcm_playing.store(false, std::memory_order_relaxed);
	}
#ifdef SYSTEM3_EMBEDDED
    int peak = audio_peak.load();
    const auto *samples = reinterpret_cast<const int16_t *>(stream);
    for (int i=0; i<len/2; ++i) peak = std::max(peak, std::abs(int(samples[i])));
    audio_peak = peak;
#endif
}

static void system3_open_audio_device()
{
	if (g_device)
		return;
	SDL_AudioSpec want;
	SDL_zero(want);
	want.freq = SAMPLE_RATE;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = 2048;
	want.callback = &audio_callback;
	g_device = SDL_OpenAudioDevice(nullptr, 0, &want, &g_device_spec, 0);
	if (g_device)
		SDL_PauseAudioDevice(g_device, g_audio_paused ? 1 : 0);
}

} // namespace

MAKO::MAKO(const Config& config, const GameId& game_id) :
	use_fm(config.use_fm),
	current_music(0),
	next_loop(0),
	game_id(game_id)
{
#ifdef SYSTEM3_EMBEDDED
    audio_peak = 0;
#endif
	if (!config.playlist.empty())
		load_playlist(config.playlist.c_str());

#ifdef _WIN32
	if (!is_cd_available()) {
		SDL_Event event = {};
		event.user.type = sdl_custom_event_type;
		event.user.code = DISABLE_CD_MENU;
		SDL_PushEvent(&event);
	}
#endif

	amus.open("AMUS.DAT");
	awav.open("AWAV.DAT");
	amse.open("AMSE.DAT");
	mda.open("AMUS.MDA");
	for (int i = 0; i <= 99; i++)
		cd_track[i] = 0;

	SDL_InitSubSystem(SDL_INIT_AUDIO);
	system3_open_audio_device();
	if (!g_device)
		WARNING("SDL_OpenAudioDevice failed: %s", SDL_GetError());

	midi = std::make_unique<MAKOMidi>(config.midi_device);
	if (!midi->is_available())
		use_fm = true;
}

MAKO::~MAKO()
{
	stop_music();
	stop_pcm();
	midi.reset();

	if (g_device) {
		SDL_CloseAudioDevice(g_device);
		g_device = 0;
	}
	g_audio_paused = false;
#ifndef __EMSCRIPTEN__
	for (const char* p : playlist)
		free(const_cast<char*>(p));
	playlist.clear();
#endif
	SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool MAKO::load_playlist(const char* path)
{
#ifdef SYSTEM3_EMBEDDED
	FILE* fp = fopen(system3_host_path(path).c_str(), "r");
#else
	FILE* fp = fopen(path, "r");
#endif
	if (!fp) {
		WARNING("Cannot open %s", path);
		return false;
	}
	char buf[256];
	while (fgets(buf, sizeof(buf) - 1, fp)) {
		for (char *p = buf; *p; p++) {
			if (*p == '\\')
				*p = '/';
			else if (*p == '\r' || *p == '\n')
				*p = '\0';
		}
		playlist.push_back(buf[0] ? strdup(buf) : NULL);
	}
	fclose(fp);
	return true;
}

void MAKO::play_music(int page)
{
	if (page <= 0) {
		stop_music();
		return;
	}
	if (current_music == page)
		return;

	stop_music();

	size_t track = (page >= 0 && page < 100) ? cd_track[page] : 0;
	if (track && is_cd_available()) {
		if (!g_device)
			return;
		if (track >= playlist.size() || !playlist[track])
			return;
		const char* file = playlist[track];
#ifdef SYSTEM3_EMBEDDED
		const std::string absolute = system3_host_path(file);
		file = absolute.c_str();
#elif defined(__ANDROID__)
		// dr_mp3/stb_vorbis open the file via fopen, which requires an absolute
		// path on Android.
		char abspath[PATH_MAX];
		if (!realpath(file, abspath))
			return;
		file = abspath;
#endif
		auto m = std::make_unique<Music>(file, next_loop, g_device_spec);
		if (!m->is_open())
			return;
		SDL_LockAudioDevice(g_device);
		music = std::move(m);
		g_music_playing.store(music->is_playing(), std::memory_order_relaxed);
		g_music_active.store(true, std::memory_order_release);
		SDL_UnlockAudioDevice(g_device);
	} else if (use_fm) {
		if (!g_device)
			return;
		std::vector<uint8_t> data = amus.load(page);
		if (data.size() < 4 + 9 * 4 ||
		    (data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 0))
			return;
		auto f = std::make_unique<MakoYmfm>(SAMPLE_RATE, std::move(data));
		SDL_LockAudioDevice(g_device);
		fm = std::move(f);
		int mark = 0, loop = 0;
		fm->get_mark(&mark, &loop);
		g_fm_mark.store(mark, std::memory_order_relaxed);
		g_fm_loop.store(loop, std::memory_order_relaxed);
		g_fm_active.store(true, std::memory_order_release);
		SDL_UnlockAudioDevice(g_device);
	} else if (midi->is_available()) {
		if (!midi->play(game_id, amus, mda, page, next_loop))
			return;
	}
	current_music = page;
	next_loop = 0;
}

void MAKO::stop_music()
{
	if (music || fm) {
		SDL_LockAudioDevice(g_device);
		std::unique_ptr<Music> old_music = std::move(music);
		std::unique_ptr<MakoYmfm> old_fm = std::move(fm);
		g_music_active.store(false, std::memory_order_release);
		g_music_playing.store(false, std::memory_order_relaxed);
		g_fm_active.store(false, std::memory_order_release);
		g_fm_mark.store(0, std::memory_order_relaxed);
		g_fm_loop.store(0, std::memory_order_relaxed);
		SDL_UnlockAudioDevice(g_device);
		// old_music/old_fm are destroyed here, outside the lock.
	}
	if (midi->is_available())
		midi->stop();
	current_music = 0;
}

bool MAKO::check_music()
{
	if (g_fm_active.load(std::memory_order_acquire))
		return !g_fm_loop.load(std::memory_order_relaxed);
	if (g_music_active.load(std::memory_order_acquire))
		return g_music_playing.load(std::memory_order_relaxed);
	return midi->is_playing();
}

#ifdef _WIN32
void MAKO::select_sound(BGMDevice dev)
{
	// 強制的に音源を変更する
	int page = current_music;
	int old_dev = (1 <= page && page <= 99 && cd_track[page]) ? BGM_CD :
		use_fm ? BGM_FM : BGM_MIDI;

	switch (dev) {
	case BGM_FM:
	case BGM_MIDI:
		for (int i = 1; i <= 99; i++)
			cd_track[i] = 0;
		if (midi->is_available())
			use_fm = dev == BGM_FM;
		else
			dev = BGM_FM;
		break;

	case BGM_CD:
		const int8_t* tracks;

		switch (game_id.game) {
		case GameId::RANCE41:
			tracks = RANCE41_tracks;
			break;
		case GameId::RANCE42:
			tracks = RANCE42_tracks;
			break;
		case GameId::DPS_ALL:
			tracks = DPSALL_tracks;
			break;

		// For the following games, the default mapping (cd_track[i] = i) works.
		case GameId::AYUMI_CD:
		case GameId::FUNNYBEE_CD:
		case GameId::ONLYYOU:
		default:
			tracks = nullptr;
		}

		if (tracks) {
			for (int i = 0; tracks[i] >= 0; i++)
				cd_track[i + 1] = tracks[i];
		} else {
			for (int i = 1; i <= 99; i++)
				cd_track[i] = i;
		}
		break;
	}

	// デバイスが変更された場合は再演奏する
	if (dev != old_dev && page) {
		stop_music();
		play_music(page);
	}
}
#endif

void MAKO::get_mark(int* mark, int* loop)
{
	if (g_fm_active.load(std::memory_order_acquire)) {
		*mark = g_fm_mark.load(std::memory_order_relaxed);
		*loop = g_fm_loop.load(std::memory_order_relaxed);
		return;
	}
	midi->get_mark(mark, loop);
}

void system3_set_audio_paused(bool paused)
{
	g_audio_paused = paused;
	if (g_device)
		SDL_PauseAudioDevice(g_device, paused ? 1 : 0);
}

void system3_handle_audio_device_removed(uint32_t dev)
{
	if (g_device && dev == static_cast<uint32_t>(g_device)) {
		SDL_CloseAudioDevice(g_device);
		g_device = 0;
		system3_open_audio_device();
	}
}

void system3_retry_audio_device()
{
	if (!g_device && SDL_WasInit(SDL_INIT_AUDIO))
		system3_open_audio_device();
}

void MAKO::play_pcm(int page, int loops)
{
	stop_pcm();
	if (!g_device)
		return;

	SDL_AudioStream* stream = nullptr;
	std::vector<uint8_t> src;

	// WAV形式 (Only You)
	std::vector<uint8_t> data = awav.load(page);
	if (!data.empty()) {
		SDL_AudioSpec spec;
		Uint8* wav;
		Uint32 wavlen;
		if (!SDL_LoadWAV_RW(SDL_RWFromConstMem(data.data(), static_cast<int>(data.size())), 1, &spec, &wav, &wavlen)) {
			WARNING("SDL_LoadWAV_RW failed: %s", SDL_GetError());
			return;
		}
		src.assign(wav, wav + wavlen);
		SDL_FreeWAV(wav);
		stream = SDL_NewAudioStream(spec.format, spec.channels, spec.freq,
								   g_device_spec.format, g_device_spec.channels, g_device_spec.freq);
	} else if (game_id.is(GameId::NISE_NAGURI)) {
		// Zero-terminated 4-bit PCM in AMUS.DAT (にせなぐりまくりたわあ).
		// An optional "MP" header supplies the frequency in units of 100 Hz.
		data = amus.load(page);
		if (data.empty())
			return;
		size_t pos = 0;
		int freq = 8000;
		if (data.size() >= 16 && data[0] == 'M' && data[1] == 'P' &&
			data[2] == 100 && data[3] == 0) {
			freq = (data[4] | (data[5] << 8)) * 100;
			pos = 16;
		}
		if (freq == 0) {
			WARNING("Invalid PCM freq in AMUS.DAT page %d", page);
			return;
		}
		while (pos < data.size() && data[pos] != 0) {
			src.push_back(data[pos] & 0xf0);
			src.push_back((data[pos] & 0x0f) << 4);
			pos++;
		}
		if (pos == data.size()) {
			WARNING("Unterminated PCM in AMUS.DAT page %d", page);
			return;
		}
		stream = SDL_NewAudioStream(AUDIO_U8, 1, freq,
								   g_device_spec.format, g_device_spec.channels, g_device_spec.freq);
	} else {
		// AMSE形式 (乙女戦記)
		data = amse.load(page);
		if (data.size() < 12)
			return;
		uint32_t amse_size = SDL_SwapLE32(*reinterpret_cast<uint32_t*>(&data[8]));
		if (amse_size > data.size())
			amse_size = static_cast<uint32_t>(data.size());
		if (amse_size <= 12)
			return;
		// 4-bit PCM -> 8-bit PCM, mono, 8000Hz
		for (uint32_t i = 12; i < amse_size; i++) {
			src.push_back(data[i] & 0xf0);
			src.push_back((data[i] & 0x0f) << 4);
		}
		stream = SDL_NewAudioStream(AUDIO_U8, 1, 8000,
								   g_device_spec.format, g_device_spec.channels, g_device_spec.freq);
	}
	if (!stream || src.empty()) {
		if (stream)
			SDL_FreeAudioStream(stream);
		else
			WARNING("SDL_NewAudioStream failed: %s", SDL_GetError());
		return;
	}
	SDL_LockAudioDevice(g_device);
	pcm_stream = stream;
	pcm_src = std::move(src);
	pcm_loops = loops ? loops : -1;
	pcm_input_finished = false;
	g_pcm_playing.store(true, std::memory_order_release);
	SDL_UnlockAudioDevice(g_device);
}

void MAKO::stop_pcm()
{
	SDL_LockAudioDevice(g_device);
	SDL_AudioStream* old = pcm_stream;
	pcm_stream = nullptr;
	pcm_src.clear();
	pcm_input_finished = false;
	g_pcm_playing.store(false, std::memory_order_release);
	SDL_UnlockAudioDevice(g_device);
	if (old)
		SDL_FreeAudioStream(old);
}

bool MAKO::check_pcm()
{
	return g_pcm_playing.load(std::memory_order_acquire);
}

bool MAKO::is_cd_available() const
{
	return !playlist.empty();
}

#ifdef SYSTEM3_EMBEDDED
int system3_host_audio_peak() { return audio_peak.load(); }
void system3_host_pause_audio(bool pause) {
	system3_set_audio_paused(pause);
}
#endif
