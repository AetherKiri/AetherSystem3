#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace system3 {

class Pc98Font {
public:
	void load(const char *encoding);
	void remember(char16_t code, std::string_view encoded, bool half_width);
	int draw(uint8_t (*screen)[640], int x, int y, char16_t code, int size, uint8_t color) const;
	bool is_chinese() const { return gb2312; }
	bool loaded() const { return !bits.empty(); }

private:
	static constexpr int WIDTH = 2048, HEIGHT = 2048, ROW_BYTES = WIDTH / 8;
	struct Cell { int x, y, width; };
	std::vector<uint8_t> bits;
	std::unordered_map<char16_t, Cell> cells;
	bool gb2312 = false;
	bool cell_nonempty(int column, int row) const;
	void draw_glyph(uint8_t (*screen)[640], int x, int y, int src_x, int src_y,
	                int src_width, int width, int height, uint8_t color) const;
};

}
