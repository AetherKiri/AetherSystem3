#include "pc98_font.h"
#include "fileio.h"
#include <algorithm>
#include <cstring>

namespace system3 {
namespace {

uint16_t rd_le16(const uint8_t* p) {
	return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t rd_le32(const uint8_t* p) {
	return static_cast<uint32_t>(p[0]) |
	       (static_cast<uint32_t>(p[1]) << 8) |
	       (static_cast<uint32_t>(p[2]) << 16) |
	       (static_cast<uint32_t>(p[3]) << 24);
}

bool is_utf8_encoding_name(const char* enc) {
	if (!enc)
		return false;
	auto eq_ci = [](const char* a, const char* b) {
		while (*a && *b) {
			unsigned char ca = static_cast<unsigned char>(*a++);
			unsigned char cb = static_cast<unsigned char>(*b++);
			if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
			if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
			if (ca != cb) return false;
		}
		return *a == '\0' && *b == '\0';
	};
	return eq_ci(enc, "UTF-8") || eq_ci(enc, "UTF8");
}

bool ank_to_zenkaku_jis(uint8_t b, bool is_gb2312, int& j1, int& j2) {
	if (b == 0x20) {
		j1 = 0x21;
		j2 = 0x21;
		return true;
	}
	if (b >= 0x21 && b <= 0x7e) {
		if (is_gb2312 ||
		    (b >= '0' && b <= '9') ||
		    (b >= 'A' && b <= 'Z') ||
		    (b >= 'a' && b <= 'z')) {
			j1 = 0x23;
			j2 = b;
			return true;
		}
		return false;
	}
	switch (b) {
	case 0xa1: j1 = 0x21; j2 = 0x23; return true; // 。
	case 0xa2: j1 = 0x21; j2 = is_gb2312 ? 0x38 : 0x56; return true; // 「
	case 0xa3: j1 = 0x21; j2 = is_gb2312 ? 0x39 : 0x57; return true; // 」
	case 0xa4: j1 = 0x21; j2 = 0x22; return true; // 、
	case 0xa5: j1 = 0x21; j2 = is_gb2312 ? 0x24 : 0x26; return true; // ・ / ·
	default: break;
	}
	if (b >= 0xa6 && b <= 0xdf) {
		static const uint16_t kana_jis[58] = {
			0x2472, 0x2421, 0x2423, 0x2425, 0x2427, 0x2429, 0x2463, 0x2465,
			0x2467, 0x2443, 0x213c, 0x2422, 0x2424, 0x2426, 0x2428, 0x242a,
			0x242b, 0x242d, 0x242f, 0x2431, 0x2433, 0x2435, 0x2437, 0x2439,
			0x243b, 0x243d, 0x243f, 0x2441, 0x2444, 0x2446, 0x2448, 0x244a,
			0x244b, 0x244c, 0x244d, 0x244e, 0x244f, 0x2452, 0x2455, 0x2458,
			0x245b, 0x245e, 0x245f, 0x2460, 0x2461, 0x2462, 0x2464, 0x2466,
			0x2468, 0x2469, 0x246a, 0x246b, 0x246c, 0x246d, 0x246f, 0x2473,
			0x212b, 0x212c,
		};
		uint16_t jis = kana_jis[b - 0xa6];
		j1 = jis >> 8;
		j2 = jis & 0xff;
		return true;
	}
	return false;
}

}

bool Pc98Font::cell_nonempty(int cx, int ry) const {
	int gx = cx * 16;
	int gy = ry * 16;
	for (int dy = 0; dy < 16; dy++) {
		size_t row_off = static_cast<size_t>(gy + dy) * ROW_BYTES + (gx >> 3);
		if (bits[row_off] != 0 || bits[row_off + 1] != 0)
			return true;
	}
	return false;
}

void Pc98Font::load(const char *encoding)
{
	if (is_utf8_encoding_name(encoding))
		return;
	auto fio = FILEIO::open("FONT.BMP", FILEIO_READ_BINARY);
	if (!fio)
		return;
	uint8_t hdr[62];
	if (!fio->read(hdr, sizeof(hdr)))
		return;
	if (hdr[0] != 'B' || hdr[1] != 'M')
		return;
	uint32_t data_off = rd_le32(hdr + 10);
	uint32_t dib_size = rd_le32(hdr + 14);
	int32_t width = static_cast<int32_t>(rd_le32(hdr + 18));
	int32_t height = static_cast<int32_t>(rd_le32(hdr + 22));
	uint16_t planes = rd_le16(hdr + 26);
	uint16_t bpp = rd_le16(hdr + 28);
	uint32_t compression = rd_le32(hdr + 30);
	if (dib_size < 40 || width != WIDTH ||
	    (height != HEIGHT && height != -HEIGHT) ||
	    planes != 1 || bpp != 1 || compression != 0 || static_cast<uint64_t>(data_off) < 22ull + dib_size)
		return;
	uint8_t pal[8];
	fio->seek(static_cast<long>(14 + dib_size), SEEK_SET);
	if (!fio->read(pal, sizeof(pal)))
		return;
	int lum0 = pal[2] * 30 + pal[1] * 59 + pal[0] * 11;
	int lum1 = pal[6] * 30 + pal[5] * 59 + pal[4] * 11;
	bool invert = lum0 < lum1;
	std::vector<uint8_t> raw(static_cast<size_t>(ROW_BYTES) * HEIGHT);
	fio->seek(static_cast<long>(data_off), SEEK_SET);
	if (!fio->read(raw.data(), raw.size()))
		return;
	bits.resize(raw.size());
	bool top_down = height < 0;
	for (int y = 0; y < HEIGHT; y++) {
		int src_y = top_down ? y : (HEIGHT - 1 - y);
		const uint8_t* sp = raw.data() + static_cast<size_t>(src_y) * ROW_BYTES;
		uint8_t* dp = bits.data() + static_cast<size_t>(y) * ROW_BYTES;
		if (invert) {
			for (int x = 0; x < ROW_BYTES; x++)
				dp[x] = static_cast<uint8_t>(~sp[x]);
		} else {
			memcpy(dp, sp, ROW_BYTES);
		}
	}
	int gb2312_ext_cells = 0;
	for (int cx = 85; cx <= 87; cx++) {
		for (int ry = 0x21; ry <= 0x7e; ry++) {
			if (cell_nonempty(cx, ry))
				gb2312_ext_cells++;
		}
	}
	gb2312 = gb2312_ext_cells >= 32;
}

void Pc98Font::remember(char16_t code, std::string_view encoded, bool half_width)
{
	if (!loaded() || encoded.empty())
		return;
	uint8_t lead = encoded.front();
	int row, col;
	if (encoded.size() == 2 && ((lead >= 0x81 && lead <= 0x9f) || (lead >= 0xe0 && lead <= 0xfc))) {
		uint8_t trail = encoded[1];
		if (trail < 0x40 || trail > 0xfc || trail == 0x7f)
			return;
		row = (lead - (lead <= 0x9f ? 0x81 : 0xc1)) * 2 + 0x21;
		if (trail >= 0x9f) {
			++row;
			col = trail - 0x7e;
		} else {
			col = trail - (trail < 0x7f ? 0x1f : 0x20);
		}
	} else if (encoded.size() == 1) {
		if (half_width || !ank_to_zenkaku_jis(lead, gb2312, row, col)) {
			cells[code] = {lead * 8, 0, 8};
			return;
		}
	} else {
		return;
	}
	if (row >= 0x21 && row <= 0x7e && col >= 0x21 && col <= 0x7e)
		cells[code] = {(row - 0x20) * 16, col * 16, 16};
}

int Pc98Font::draw(uint8_t (*screen)[640], int x, int y, char16_t code, int size, uint8_t color) const
{
	auto it = cells.find(code);
	if (it == cells.end()) return 0;
	const Cell &cell = it->second;
	int width = cell.width == 8 ? std::max(1, size / 2) : size;
	draw_glyph(screen, x, y, cell.x, cell.y, cell.width, width, size, color);
	return width;
}

void Pc98Font::draw_glyph(uint8_t (*screen)[640], int x, int y, int src_x, int src_y,
                          int src_width, int width, int height, uint8_t color) const
{
	int x0 = std::max(0, -x), x1 = std::min(width, 640 - x);
	int y0 = std::max(0, -y), y1 = std::min(height, 480 - y);
	if (x0 >= x1 || y0 >= y1) return;
	bool native_size = width == src_width && height == 16;
	for (int dy = y0; dy < y1; ++dy) {
		int sy = src_y + (native_size ? dy : dy * 16 / height);
		const uint8_t *row = bits.data() + sy * ROW_BYTES + src_x / 8;
		for (int dx = x0; dx < x1; ++dx) {
			int sx = native_size ? dx : dx * src_width / width;
			if (row[sx / 8] & (0x80 >> (sx % 8)))
				screen[y + dy][x + dx] = color;
		}
	}
}
}
