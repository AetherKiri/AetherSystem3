#ifdef SYSTEM3_EMBEDDED
#include "embedded.h"
#endif
/*
	ALICE SOFT SYSTEM 3 for Win32

	[ AGS - draw ]
*/

#include "ags.h"
#include <string.h>

extern SDL_Window* g_window;
extern SDL_Renderer* g_renderer;

void AGS::load_cursor(int page, uint8_t flags)
{
#ifdef SYSTEM3_EMBEDDED
	return;
#endif
	// カーソルCGをロードする
	auto j_backup = cg_dest;
	ScreenId dest = dest_screen;

	cg_dest = {0, 0};
	dest_screen = SCREEN_BACK;

	load_cg(page, -1, flags);

	cg_dest = j_backup;
	dest_screen = dest;

	// フォントの生成
	for(int i = 0; i < 10; i++) {
		// パターン読み込み
		uint8 pat[34][34];
		memset(pat, 0, sizeof(pat));

		for(int y = 0; y < 32; y++) {
			for(int x = 0; x < 32; x++) {
				pat[y + 1][x + 1] = (vram[SCREEN_BACK][y >> 1][(x >> 1) + 16 * i] & 0xf) ? 1 : 0;
			}
		}

		// パターン縁取り
		for(int y = 1; y <= 32; y++) {
			for(int x = 1; x <= 32; x++) {
				if(pat[y][x] == 0 && (pat[y - 1][x] == 1 || pat[y + 1][x] == 1 || pat[y][x - 1] == 1 || pat[y][x + 1] == 1)) {
					pat[y][x] = 2;
				}
			}
		}

		// フォント生成 (SDL2: mask=1 opaque, data=0 white / data=1 black)
		uint8 data[128], mask[128];
		memset(data, 0, sizeof(data));
		memset(mask, 0, sizeof(mask));

		for(int y = 0; y < 32; y++) {
			for(int x = 0; x < 32; x += 8) {
				mask[y * 4 + (x >> 3)]  = (pat[y + 1][x + 1] != 0) ? 0x80 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 2] != 0) ? 0x40 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 3] != 0) ? 0x20 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 4] != 0) ? 0x10 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 5] != 0) ? 0x08 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 6] != 0) ? 0x04 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 7] != 0) ? 0x02 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 8] != 0) ? 0x01 : 0;

				data[y * 4 + (x >> 3)]  = (pat[y + 1][x + 1] == 2) ? 0x80 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 2] == 2) ? 0x40 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 3] == 2) ? 0x20 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 4] == 2) ? 0x10 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 5] == 2) ? 0x08 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 6] == 2) ? 0x04 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 7] == 2) ? 0x02 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 8] == 2) ? 0x01 : 0;
			}
		}
		if(hCursor[i]) {
			sdl::DestroyCursor(hCursor[i]);
		}
		hCursor[i] = SDL_CreateCursor(data, mask, 32, 32, 2, 2);
	}
}

void AGS::select_cursor()
{
#ifdef SYSTEM3_EMBEDDED
	return;
#endif
	if(cursor_index == 0) {
		SDL_SetCursor(SDL_GetDefaultCursor());
	} else if(1 <= cursor_index && cursor_index <= 10 && hCursor[cursor_index - 1]) {
		SDL_SetCursor(hCursor[cursor_index - 1]);
	}
}
