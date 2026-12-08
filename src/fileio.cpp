#ifdef SYSTEM3_EMBEDDED
#include "embedded.h"
#endif
/*
	ALICE SOFT SYSTEM 3 for Win32

	[ File I/O ]
*/

#include "fileio.h"
#include <ctype.h>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <string.h>
#include <stdlib.h>
#include <sys/types.h>
#ifndef _WIN32
#include <dirent.h>
#include <unistd.h>
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

std::string FILEIO::savedir = ".";

namespace {

std::string savefile_name(int index) {
	std::string name = "ASLEEP_A.DAT";
	name[7] += index - 1;
	return name;
}

#ifndef _WIN32
struct DirCacheEntry {
	bool has_stat = false;
	dev_t dev = 0;
	ino_t ino = 0;
	off_t size = 0;
	time_t mtime_sec = 0;
	long mtime_nsec = 0;
	time_t ctime_sec = 0;
	long ctime_nsec = 0;
	std::unordered_map<std::string, std::string> lower_to_actual;
};

std::mutex g_dir_cache_mutex;
std::unordered_map<std::string, DirCacheEntry> g_dir_cache;
std::string g_cached_cwd;

std::string ascii_lower(const char* s) {
	std::string out;
	if (!s)
		return out;
	out.reserve(strlen(s));
	for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
		unsigned char c = *p;
		out.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? (c + ('a' - 'A')) : c));
	}
	return out;
}

std::string make_dir_cache_key_locked(const std::string& dir) {
	if (!dir.empty() && dir[0] == '/')
		return dir;
	if (g_cached_cwd.empty()) {
		char cwd[4096];
		if (getcwd(cwd, sizeof(cwd)))
			g_cached_cwd = cwd;
	}
	if (!g_cached_cwd.empty())
		return g_cached_cwd + "\n" + dir;
	return dir;
}

void read_dir_stat(const struct stat& st, DirCacheEntry& out) {
	out.has_stat = true;
	out.dev = st.st_dev;
	out.ino = st.st_ino;
	out.size = st.st_size;
#if defined(__APPLE__)
	out.mtime_sec = st.st_mtimespec.tv_sec;
	out.mtime_nsec = st.st_mtimespec.tv_nsec;
	out.ctime_sec = st.st_ctimespec.tv_sec;
	out.ctime_nsec = st.st_ctimespec.tv_nsec;
#elif defined(__linux__) || defined(__ANDROID__)
	out.mtime_sec = st.st_mtim.tv_sec;
	out.mtime_nsec = st.st_mtim.tv_nsec;
	out.ctime_sec = st.st_ctim.tv_sec;
	out.ctime_nsec = st.st_ctim.tv_nsec;
#else
	out.mtime_sec = st.st_mtime;
	out.mtime_nsec = 0;
	out.ctime_sec = st.st_ctime;
	out.ctime_nsec = 0;
#endif
}

bool dir_stat_matches(const DirCacheEntry& a, const DirCacheEntry& b) {
	return a.has_stat && b.has_stat &&
	       a.dev == b.dev &&
	       a.ino == b.ino &&
	       a.size == b.size &&
	       a.mtime_sec == b.mtime_sec &&
	       a.mtime_nsec == b.mtime_nsec &&
	       a.ctime_sec == b.ctime_sec &&
	       a.ctime_nsec == b.ctime_nsec;
}

std::string FindFileCached(const std::string& dir, const char* filename, bool force_refresh, bool* matched) {
	if (matched)
		*matched = false;
	std::string path = dir + "/" + filename;
	std::string lower = ascii_lower(filename);
	const bool is_game_dir = (dir == ".");

	std::lock_guard<std::mutex> lock(g_dir_cache_mutex);
	std::string key = make_dir_cache_key_locked(dir);
	auto it = g_dir_cache.find(key);
	bool need_scan = force_refresh || it == g_dir_cache.end();
	DirCacheEntry cur_meta;
	if (!need_scan && !is_game_dir) {
		struct stat st;
		if (stat(dir.c_str(), &st) == 0)
			read_dir_stat(st, cur_meta);
		need_scan = !dir_stat_matches(it->second, cur_meta);
	}
	if (need_scan) {
		if (!cur_meta.has_stat) {
			struct stat st;
			if (stat(dir.c_str(), &st) == 0)
				read_dir_stat(st, cur_meta);
		}
		if (g_dir_cache.size() >= 16 && it == g_dir_cache.end())
			g_dir_cache.clear();
		DirCacheEntry entry = cur_meta;
		if (DIR* d = opendir(dir.c_str())) {
			while (struct dirent* de = readdir(d)) {
				std::string low = ascii_lower(de->d_name);
				auto existing = entry.lower_to_actual.find(low);
				if (existing == entry.lower_to_actual.end() ||
				    strcmp(de->d_name, existing->second.c_str()) < 0) {
					entry.lower_to_actual[low] = de->d_name;
				}
			}
			closedir(d);
		}
		it = g_dir_cache.insert_or_assign(key, std::move(entry)).first;
	}
	auto fit = it->second.lower_to_actual.find(lower);
	if (fit != it->second.lower_to_actual.end()) {
		if (matched)
			*matched = true;
		return dir + "/" + fit->second;
	}
	return path;
}

void RecordCreatedFile(const std::string& dir, const std::string& actual_path) {
	size_t slash = actual_path.find_last_of('/');
	std::string base = (slash == std::string::npos) ? actual_path : actual_path.substr(slash + 1);
	struct stat st;
	DirCacheEntry cur_meta;
	if (stat(dir.c_str(), &st) == 0)
		read_dir_stat(st, cur_meta);
	std::lock_guard<std::mutex> lock(g_dir_cache_mutex);
	std::string key = make_dir_cache_key_locked(dir);
	auto it = g_dir_cache.find(key);
	if (it != g_dir_cache.end()) {
		it->second.has_stat = cur_meta.has_stat;
		it->second.dev = cur_meta.dev;
		it->second.ino = cur_meta.ino;
		it->second.size = cur_meta.size;
		it->second.mtime_sec = cur_meta.mtime_sec;
		it->second.mtime_nsec = cur_meta.mtime_nsec;
		it->second.ctime_sec = cur_meta.ctime_sec;
		it->second.ctime_nsec = cur_meta.ctime_nsec;
		it->second.lower_to_actual[ascii_lower(base.c_str())] = base;
	}
}
#endif

} // namespace

void fileio_clear_dir_cache()
{
#ifndef _WIN32
	std::lock_guard<std::mutex> lock(g_dir_cache_mutex);
	g_dir_cache.clear();
	g_cached_cwd.clear();
#endif
}

void FILEIO::set_savedir(const std::string& dir)
{
	savedir = dir;
	while (!savedir.empty() && savedir.back() == '/')
		savedir.pop_back();
	fileio_clear_dir_cache();
}

int FILEIO::stat_save(int index, struct stat* buf)
{
#ifdef SYSTEM3_EMBEDDED
	return stat(system3_host_path(savefile_name(index).c_str(), true).c_str(), buf);
#else
	std::string name = savefile_name(index);
	std::string exact = savedir + "/" + name;
	if (stat(exact.c_str(), buf) == 0)
		return 0;
#ifndef _WIN32
	bool matched = false;
	std::string path = FindFileCached(savedir, name.c_str(), false, &matched);
	if (matched && path != exact) {
		if (stat(path.c_str(), buf) == 0)
			return 0;
		path = FindFileCached(savedir, name.c_str(), true, &matched);
		if (matched)
			return stat(path.c_str(), buf);
	}
#endif
	return -1;
#endif
}

FILEIO::~FILEIO(void)
{
	fclose(fp);
#ifdef __EMSCRIPTEN__
	if (mode_ & FILEIO_WRITE_BINARY)
		EM_ASM( xsystem35.shell.syncfs(); );
#endif
}

// static
std::unique_ptr<FILEIO> FILEIO::open(const char *file_name, int mode)
{
#ifdef SYSTEM3_EMBEDDED
	std::string path = system3_host_path(file_name, mode & FILEIO_SAVEDATA, mode & FILEIO_WRITE_BINARY);
#else
	const std::string dir = (mode & FILEIO_SAVEDATA) ? savedir : ".";
	#endif
	mode &= ~FILEIO_SAVEDATA;

	FILE* fp = NULL;
#ifdef SYSTEM3_EMBEDDED
	if (mode == FILEIO_READ_BINARY || mode == FILEIO_WRITE_BINARY)
		fp = fopen(path.c_str(), mode == FILEIO_READ_BINARY ? "rb" : "wb");
#else
	if (mode == FILEIO_READ_BINARY) {
		std::string exact = dir + "/" + file_name;
		fp = fopen(exact.c_str(), "rb");
#ifndef _WIN32
		if (!fp) {
			bool matched = false;
			std::string path = FindFileCached(dir, file_name, false, &matched);
			if (matched && path != exact) {
				fp = fopen(path.c_str(), "rb");
				if (!fp) {
					path = FindFileCached(dir, file_name, true, &matched);
					if (matched)
						fp = fopen(path.c_str(), "rb");
				}
			}
		}
#endif
	} else if (mode == FILEIO_WRITE_BINARY) {
		std::string exact = dir + "/" + file_name;
		std::string path = exact;
#ifndef _WIN32
		if (access(exact.c_str(), F_OK) != 0) {
			path = FindFileCached(dir, file_name, false, nullptr);
		}
#endif
		fp = fopen(path.c_str(), "wb");
#ifndef _WIN32
		if (fp)
			RecordCreatedFile(dir, path);
#endif
	}
#endif
	return fp ? std::unique_ptr<FILEIO>(new FILEIO(fp, mode)) : nullptr;
}

//static
std::unique_ptr<FILEIO> FILEIO::open_save(int index, int mode)
{
	return open(savefile_name(index).c_str(), mode | FILEIO_SAVEDATA);
}

std::string FILEIO::gets()
{
	std::string s;
	for (;;) {
		int c = getc();
		if (c == EOF)
			break;
		if (c == '\r') {
			int next = getc();
			if (next != '\n' && next != EOF)
				ungetc(next, fp);
			break;
		}
		if (c == '\n')
			break;
		s.push_back(c);
	}
	return s;
}

std::string FILEIO::read_string(size_t size) {
	std::vector<char> buf(size + 1);
	if (fread(buf.data(), size, 1, fp) != 1) {
		return std::string();
	}
	return std::string(buf.data());
}

bool FILEIO::write_string(const std::string& str, size_t size) {
	std::vector<char> buf(size);
	memcpy(buf.data(), str.c_str(), std::min(size, str.size()));
	return fwrite(buf.data(), size, 1, fp) == 1;
}
