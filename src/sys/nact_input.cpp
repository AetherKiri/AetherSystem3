#ifdef SYSTEM3_EMBEDDED
#include "embedded.h"
#endif
/*
	ALICE SOFT SYSTEM 3 for Win32

	[ NACT - input ]
*/

#ifdef _WIN32
#include <windows.h>
#undef ERROR
#endif
#include "nact.h"
#include "ags.h"
#include "texthook.h"
#include "debugger/debugger.h"

enum TouchState {
	TOUCH_NONE,
	TOUCH_LBUTTON,
	TOUCH_RBUTTON,
};

#include <algorithm>
#include <vector>

extern SDL_Window* g_window;
extern SDL_Renderer* g_renderer;
void system3_set_audio_paused(bool paused);
void system3_handle_audio_device_removed(uint32_t dev);
void system3_retry_audio_device();

struct ActiveTouchFinger {
	SDL_TouchID touch_id;
	SDL_FingerID finger_id;
	bool is_edge;
};

static int mousex, mousey, wheel;
static TouchState touch_state = TOUCH_NONE;
static TouchState pending_touch_tap = TOUCH_NONE;
static Uint32 pending_touch_tap_tick = 0;
static std::vector<ActiveTouchFinger> active_touch_fingers;
static int touch_gesture_max_fingers = 0;
static bool ignore_pending_touch_tap = false;
static bool last_key_used_pointer = false;

static void recompute_touch_state()
{
	const size_t count = active_touch_fingers.size();
	if (count == 0) {
		touch_state = TOUCH_NONE;
		touch_gesture_max_fingers = 0;
	} else if (touch_gesture_max_fingers >= 3) {
		touch_state = TOUCH_NONE;
		pending_touch_tap = TOUCH_NONE;
	} else if (touch_gesture_max_fingers == 2) {
		touch_state = (count == 2) ? TOUCH_RBUTTON : TOUCH_NONE;
	} else if (count == 1) {
		touch_state = active_touch_fingers[0].is_edge ? TOUCH_RBUTTON : TOUCH_LBUTTON;
	} else if (count == 2) {
		touch_state = TOUCH_RBUTTON;
	} else {
		touch_state = TOUCH_NONE;
		pending_touch_tap = TOUCH_NONE;
	}
}

static void clear_touch_tracking()
{
	touch_state = TOUCH_NONE;
	pending_touch_tap = TOUCH_NONE;
	pending_touch_tap_tick = 0;
	active_touch_fingers.clear();
	touch_gesture_max_fingers = 0;
	ignore_pending_touch_tap = false;
}

static void reconcile_touch_fingers()
{
	if (active_touch_fingers.empty())
		return;
	const size_t before = active_touch_fingers.size();
	active_touch_fingers.erase(
		std::remove_if(active_touch_fingers.begin(), active_touch_fingers.end(),
			[](const ActiveTouchFinger& f) {
#if SYSTEM3_SDL_VERSION == 3
				int count = 0;
				SDL_Finger **fingers = SDL_GetTouchFingers(f.touch_id, &count);
				bool found = false;
				for (int i = 0; i < count; ++i)
					found |= fingers[i]->id == f.finger_id;
				SDL_free(fingers);
				return !found;
#else
				int n = SDL_GetNumTouchFingers(f.touch_id);
				if (n <= 0)
					return true;
				bool any_valid = false;
				for (int i = 0; i < n; ++i) {
					SDL_Finger* lf = SDL_GetTouchFinger(f.touch_id, i);
					if (!lf)
						continue;
					any_valid = true;
					if (lf->id == f.finger_id)
						return false;
				}
				return any_valid;
#endif
			}),
		active_touch_fingers.end());
	if (active_touch_fingers.size() != before) {
		touch_gesture_max_fingers = static_cast<int>(active_touch_fingers.size());
		if (touch_gesture_max_fingers == 0) {
			pending_touch_tap = TOUCH_NONE;
		}
		recompute_touch_state();
	}
}

void system3_clear_touch_tracking()
{
	clear_touch_tracking();
}

uint32_t NACT::pointer_buttons() const
{
#ifdef SYSTEM3_EMBEDDED
	return system3_host_mouse();
#else
	return SDL_GetMouseState(nullptr, nullptr);
#endif
}

bool NACT::last_key_from_pointer() const
{
	return last_key_used_pointer;
}

void system3_reset_input_state()
{
	mousex = 0;
	mousey = 0;
	wheel = 0;
	last_key_used_pointer = false;
	clear_touch_tracking();
}

void NACT::handle_event(SDL_Event e)
{
#if SYSTEM3_SDL_VERSION == 2 && !defined(__EMSCRIPTEN__)
	if (e.type == SDL_APP_WILLENTERBACKGROUND ||
	    e.type == SDL_APP_DIDENTERBACKGROUND) {
		clear_touch_tracking();
		ags->set_backgrounded(true);
		system3_set_audio_paused(true);
		if (e.type == SDL_APP_WILLENTERBACKGROUND && g_renderer) {
			SDL_RenderFlush(g_renderer);
		}
	} else if (e.type == SDL_APP_WILLENTERFOREGROUND ||
	           e.type == SDL_APP_DIDENTERFOREGROUND) {
		clear_touch_tracking();
		ags->set_backgrounded(false);
		system3_set_audio_paused(false);
		system3_retry_audio_device();
		ags->invalidate_screen(0, 0, ags->screen_width, ags->screen_height);
	} else if (e.type == SDL_AUDIODEVICEREMOVED) {
		if (!e.adevice.iscapture)
			system3_handle_audio_device_removed(e.adevice.which);
	} else if (e.type == SDL_AUDIODEVICEADDED) {
		if (!e.adevice.iscapture)
			system3_retry_audio_device();
	} else if (e.type == SDL_RENDER_DEVICE_RESET ||
	           e.type == SDL_RENDER_TARGETS_RESET) {
		ags->reset_textures();
		ags->invalidate_screen(0, 0, ags->screen_width, ags->screen_height);
	} else if (e.type == SDL_WINDOWEVENT) {
		if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST ||
		    e.window.event == SDL_WINDOWEVENT_MINIMIZED ||
		    e.window.event == SDL_WINDOWEVENT_LEAVE) {
			clear_touch_tracking();
		}
		if (e.window.event == SDL_WINDOWEVENT_EXPOSED ||
		    e.window.event == SDL_WINDOWEVENT_RESIZED ||
		    e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
		    e.window.event == SDL_WINDOWEVENT_RESTORED) {
			ags->invalidate_screen(0, 0, ags->screen_width, ags->screen_height);
		}
	}
#elif SYSTEM3_SDL_VERSION == 3
	if (e.type == SDL_EVENT_WILL_ENTER_BACKGROUND || e.type == SDL_EVENT_DID_ENTER_BACKGROUND) {
		clear_touch_tracking();
		ags->set_backgrounded(true);
	} else if (e.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
		clear_touch_tracking();
		ags->set_backgrounded(false);
	} else if (e.type == SDL_EVENT_RENDER_DEVICE_RESET || e.type == SDL_EVENT_RENDER_TARGETS_RESET) {
		ags->reset_textures();
	}
#endif
	if (handle_platform_event(e))
		return;

	switch (e.type) {
	case sdl::EVENT_QUIT:
		show_quit_dialog();
		break;

#ifdef __ANDROID__
	case sdl::EVENT_KEY_UP:
		if (sdl::GetKeyScancode(e.key) == SDL_SCANCODE_AC_BACK) {
			show_quit_dialog();
		}
		break;
#endif

#ifdef SYSTEM3_EMBEDDED
	case sdl::EVENT_MOUSE_BUTTON_DOWN:
	case sdl::EVENT_MOUSE_BUTTON_UP:
		mousex = e.button.x * ags->screen_width / ags->window_width;
		mousey = e.button.y * ags->screen_height / ags->window_height;
		break;
#endif
	case sdl::EVENT_MOUSE_MOTION: {
		float render_x, render_y;
#ifdef SYSTEM3_EMBEDDED
		render_x = e.motion.x;
		render_y = e.motion.y;
#else
		sdl::RenderCoordinatesFromWindow(g_renderer, e.motion.x, e.motion.y,
			&render_x, &render_y);
#endif
		mousex = render_x * ags->screen_width / ags->window_width;
		mousey = render_y * ags->screen_height / ags->window_height;
		break;
	}

	case sdl::EVENT_MOUSE_WHEEL:
		wheel += e.wheel.y * (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
		break;

	case sdl::EVENT_FINGER_DOWN:
	case sdl::EVENT_FINGER_UP:
	case sdl::EVENT_FINGER_MOTION:
		mousex = e.tfinger.x * ags->screen_width;
		mousey = e.tfinger.y * ags->screen_height;
		{
			const bool is_edge = e.tfinger.x <= 0.0f || e.tfinger.x >= 1.0f ||
				e.tfinger.y <= 0.0f || e.tfinger.y >= 1.0f;
			const TouchState single_touch = is_edge ? TOUCH_RBUTTON : TOUCH_LBUTTON;
			const int live_fingers = sdl::GetNumTouchFingers(sdl::GetTouchID(e.tfinger));
			const Uint32 now_ticks = static_cast<Uint32>(SDL_GetTicks());
#if SYSTEM3_SDL_VERSION == 3
			Uint32 tap_tick = static_cast<Uint32>(SDL_NS_TO_MS(e.tfinger.timestamp));
#else
			Uint32 tap_tick = e.tfinger.timestamp;
#endif
			if (tap_tick == 0 || static_cast<Sint32>(tap_tick - now_ticks) > 0) {
				tap_tick = now_ticks;
			}

			auto find_finger = [&]() {
				return std::find_if(active_touch_fingers.begin(), active_touch_fingers.end(),
					[&](const ActiveTouchFinger& f) {
						return f.touch_id == sdl::GetTouchID(e.tfinger) && f.finger_id == sdl::GetFingerID(e.tfinger);
					});
			};

			if (e.type == sdl::EVENT_FINGER_DOWN) {
				auto it = find_finger();
				if (it != active_touch_fingers.end()) {
					it->is_edge = is_edge;
				} else if (active_touch_fingers.size() < 16) {
					active_touch_fingers.push_back({sdl::GetTouchID(e.tfinger), sdl::GetFingerID(e.tfinger), is_edge});
				}
				int active_count = static_cast<int>(active_touch_fingers.size());
				if (active_count > touch_gesture_max_fingers) {
					touch_gesture_max_fingers = active_count;
				}
				int effective_gesture = std::max(touch_gesture_max_fingers, live_fingers);
				if (effective_gesture == 1) {
					pending_touch_tap = single_touch;
					pending_touch_tap_tick = tap_tick;
				} else if (effective_gesture == 2) {
					pending_touch_tap = TOUCH_RBUTTON;
					pending_touch_tap_tick = tap_tick;
				} else {
					pending_touch_tap = TOUCH_NONE;
				}
			} else if (e.type == sdl::EVENT_FINGER_MOTION) {
				auto it = find_finger();
				if (it != active_touch_fingers.end()) {
					it->is_edge = is_edge;
				}
			} else if (e.type == sdl::EVENT_FINGER_UP) {
				active_touch_fingers.erase(
					std::remove_if(active_touch_fingers.begin(), active_touch_fingers.end(),
						[&](const ActiveTouchFinger& f) {
							return f.touch_id == sdl::GetTouchID(e.tfinger) && f.finger_id == sdl::GetFingerID(e.tfinger);
						}),
					active_touch_fingers.end());
				if (active_touch_fingers.empty()) {
					touch_gesture_max_fingers = 0;
				}
			}

			if (live_fingers >= 3) {
				touch_state = TOUCH_NONE;
				pending_touch_tap = TOUCH_NONE;
				if (live_fingers > touch_gesture_max_fingers) {
					touch_gesture_max_fingers = live_fingers;
				}
			} else if (live_fingers == 0) {
				touch_state = TOUCH_NONE;
				if (active_touch_fingers.empty()) {
					touch_gesture_max_fingers = 0;
				}
			} else {
				recompute_touch_state();
				if (touch_state == TOUCH_NONE && e.type != sdl::EVENT_FINGER_UP && touch_gesture_max_fingers < 3) {
					if (live_fingers == 2) {
						touch_state = TOUCH_RBUTTON;
					} else if (touch_gesture_max_fingers < 2) {
						touch_state = single_touch;
					}
				}
			}
		}
		break;

	default:
#ifdef ENABLE_DEBUGGER
		if (e.type == sdl_custom_event_type) {
			switch (e.user.code) {
			case DEBUGGER_COMMAND:
				g_debugger->post_command(e.user.data1);
				break;
			}
		}
#endif
		break;
	}
}

void NACT::pump_events()
{
	SDL_Event e;
	#ifdef SYSTEM3_EMBEDDED
	while (system3_host_poll_event(&e))
#else
	while (SDL_PollEvent(&e))
#endif
	{
		handle_event(std::move(e));
	}
	reconcile_touch_fingers();
}

void NACT::process_next_event()
{
	SDL_Event e;
#ifdef SYSTEM3_EMBEDDED
	system3_host_wait_event(&e);
#else
	SDL_WaitEvent(&e);
#endif
	handle_event(std::move(e));
}

uint8 NACT::get_key(bool notify_texthook)
{
	uint8 val = 0;

	if (notify_texthook)
		texthook_keywait();

	pump_events();

	// キーボード＆マウス
#ifdef SYSTEM3_EMBEDDED
	const auto* key = system3_host_keyboard();
#else
	const auto* key = SDL_GetKeyboardState(NULL);
#endif
	Uint32 mouse = pointer_buttons();

	if(key[SDL_SCANCODE_UP    ] || key[SDL_SCANCODE_KP_8 ] ) val |= 0x01;
	if(key[SDL_SCANCODE_DOWN  ] || key[SDL_SCANCODE_KP_2 ] ) val |= 0x02;
	if(key[SDL_SCANCODE_LEFT  ] || key[SDL_SCANCODE_KP_4 ] ) val |= 0x04;
	if(key[SDL_SCANCODE_RIGHT ] || key[SDL_SCANCODE_KP_6 ] ) val |= 0x08;
	TouchState active_touch = touch_state;
	if (!ignore_pending_touch_tap) {
		if (active_touch == TOUCH_NONE && pending_touch_tap != TOUCH_NONE &&
		    static_cast<Uint32>(SDL_GetTicks() - pending_touch_tap_tick) <= 250u) {
			active_touch = pending_touch_tap;
		}
		pending_touch_tap = TOUCH_NONE;
	}
	last_key_used_pointer = ((mouse & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK)) != 0) || active_touch != TOUCH_NONE;
	if(key[SDL_SCANCODE_RETURN] || mouse & SDL_BUTTON_LMASK || active_touch == TOUCH_LBUTTON) val |= 0x10;
	if(key[SDL_SCANCODE_SPACE ] || mouse & SDL_BUTTON_RMASK || active_touch == TOUCH_RBUTTON) val |= 0x20;
	if(key[SDL_SCANCODE_ESCAPE]                            ) val |= 0x40;
	if(key[SDL_SCANCODE_TAB   ]                            ) val |= 0x80;

	// マウス移動で方向入力はサポートしない

	if(sdl_gamecontroller) {
		if(sdl::GetGamepadButton(sdl_gamecontroller, sdl::GAMEPAD_BUTTON_DPAD_UP) || sdl::GetGamepadAxis(sdl_gamecontroller, sdl::GAMEPAD_AXIS_LEFTY) <= -8000) val |= 0x01;
		if(sdl::GetGamepadButton(sdl_gamecontroller, sdl::GAMEPAD_BUTTON_DPAD_DOWN) || sdl::GetGamepadAxis(sdl_gamecontroller, sdl::GAMEPAD_AXIS_LEFTY) >= 8000) val |= 0x02;
		if(sdl::GetGamepadButton(sdl_gamecontroller, sdl::GAMEPAD_BUTTON_DPAD_LEFT) || sdl::GetGamepadAxis(sdl_gamecontroller, sdl::GAMEPAD_AXIS_LEFTX) <= -8000) val |= 0x04;
		if(sdl::GetGamepadButton(sdl_gamecontroller, sdl::GAMEPAD_BUTTON_DPAD_RIGHT) || sdl::GetGamepadAxis(sdl_gamecontroller, sdl::GAMEPAD_AXIS_LEFTX) >= 8000) val |= 0x08;
		if(sdl::GetGamepadButton(sdl_gamecontroller, sdl::GAMEPAD_BUTTON_SOUTH)) val |= 0x10;
		if(sdl::GetGamepadButton(sdl_gamecontroller, sdl::GAMEPAD_BUTTON_EAST)) val |= 0x20;
		if(sdl::GetGamepadButton(sdl_gamecontroller, sdl::GAMEPAD_BUTTON_WEST)) val |= 0x40;
		if(sdl::GetGamepadButton(sdl_gamecontroller, sdl::GAMEPAD_BUTTON_NORTH)) val |= 0x80;
	}

	return val;
}

void NACT::wait_key_release(uint8_t mask) {
	struct ScopedIgnorePendingTap {
		bool prev;
		ScopedIgnorePendingTap() : prev(ignore_pending_touch_tap) { ignore_pending_touch_tap = true; }
		~ScopedIgnorePendingTap() { ignore_pending_touch_tap = prev; }
	};
	pending_touch_tap = TOUCH_NONE;
	ScopedIgnorePendingTap guard;
	while (!terminate && (get_key(false) & mask))
		sys_sleep(16);
}

void NACT::get_cursor(int* x, int* y)
{
	pump_events();
	*x = mousex;
	*y = mousey;
}

void NACT::set_cursor(int x, int y)
{
	if (!mouse_move_enabled)
		return;
#ifdef SYSTEM3_EMBEDDED
	mousex = x;
	mousey = y;
#else
	sdl::RenderCoordinatesToWindow(g_renderer, g_window, &x, &y);
	SDL_WarpMouseInWindow(g_window, x, y);
#endif
}

int NACT::get_wheel()
{
	int val = wheel;
	wheel = 0;
	return val;
}

void NACT::show_quit_dialog()
{
#ifdef SYSTEM3_EMBEDDED
	quit(0);
	return;
#endif
	const SDL_MessageBoxButtonData buttons[] = {
		{ SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Quit" },
		{ SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel" },
	};
	const SDL_MessageBoxData messagebox_data = {
		SDL_MESSAGEBOX_INFORMATION,
		g_window,
		"System3",
		"Quit game?\nAny unsaved progress will be lost.",
		SDL_arraysize(buttons),
		buttons,
	};
	clear_touch_tracking();
	int buttonid = 0;
	if (!sdl::ShowMessageBox(&messagebox_data, &buttonid)) {
		WARNING("error displaying message box");
		buttonid = 1;
	}
	clear_touch_tracking();
	if (buttonid == 1) {
		quit(0);
	}
}

#ifdef __EMSCRIPTEN__
extern "C" {

EMSCRIPTEN_KEEPALIVE
void simulate_right_button(int pressed) {
	touch_state = pressed ? TOUCH_RBUTTON : TOUCH_NONE;
}

} // extern "C"
#endif

#ifdef SYSTEM3_EMBEDDED
void system3_host_reset_cursor() {
	mousex = mousey = wheel = 0;
	touch_state = TOUCH_NONE;
}
#endif
