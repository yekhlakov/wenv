#include <format>
#include "Window.h"
#include "Display.h"
#include "../apps/App.h"
#include "../Context.h"

namespace Wenv::Display
{

// The current modifier state: 1 = Ctrl, 2 = Shift, 4 = Alt
int Window::current_mods () const
{
	int mods = 0;

	if (key_state[VK_CONTROL])
	{
		mods |= 1;
	}
	if (key_state[VK_SHIFT])
	{
		mods |= 2;
	}
	if (key_state[VK_MENU])
	{
		mods |= 4;
	}

	return mods;
}

void Window::handle_keydown (WPARAM wParam, LPARAM lParam)
{
	key_state[wParam] = true;
	dispatch_key_event (wParam, current_mods (), true);
}

void Window::handle_keyup (WPARAM wParam, LPARAM lParam)
{
	key_state[wParam] = false;
	dispatch_key_event (wParam, current_mods (), false);
}

// The window has lost the keyboard focus (e.g. to the alt-tab switcher): the
// releases of the keys held at this moment will never be reported, so they are
// all released here, propagating the keyup events to the apps as usual
void Window::handle_killfocus ()
{
	for (int key = 0; key < 256; key++)
	{
		if (key_state[key])
		{
			handle_keyup (key, 0);
		}
	}
}

// Dispatch a key press or key release to the apps of the display: while a modal
// is visible every event goes to the modal apps only, unless it is a popup and
// the app does not consume a key press: then the popup closes and the key is
// processed by the normal apps below. Otherwise the event is forwarded to the
// apps that want all keypresses (e.g. the func menu) and then to the focused
// app (if any). The Escape key closes the display when no app has consumed it,
// so the apps own the key
void Window::dispatch_key_event (WPARAM wParam, int mods, bool pressed)
{
	if (current_display->current_modal != nullptr)
	{
		auto modal = current_display->current_modal;
		auto ctx = current_display->get_context ("modal");
		bool consumed = false;

		if (ctx != nullptr)
		{
			consumed = forward_key_to_apps (modal->apps, ctx, wParam, mods, pressed);
		}

		// An unhandled key press closes the popup and falls through to the
		// normal apps; key releases never close it
		if (modal->is_popup && pressed && !consumed)
		{
			current_display->close_modal ();
		}
		else
		{
			invalidate_modified ();
			return;
		}
	}

	auto focused_context = current_display->focused_context;

	if (focused_context == nullptr)
	{
		// No context has focus - ignore the key event
		return;
	}

	// The event goes to the apps that want every keypress first; once one of
	// them consumes it, the focused app gets nothing
	if (forward_key_to_apps (current_display->listening_apps, focused_context, wParam, mods, pressed))
	{
		invalidate_modified ();
		return;
	}

	auto focused_app = focused_context->get<::Wenv::Apps::App> ("focused-app");
	auto consumed = focused_app != nullptr
		&& forward_key_to_apps ({ focused_app }, focused_context, wParam, mods, pressed);

	// The Escape closes the current display only when no app has consumed
	// it, and only when pressed (not on release)
	if (!consumed && pressed && wParam == VK_ESCAPE && display_stack.size () > 1)
	{
		close_current_display ();
		return;
	}

	invalidate_modified ();
}

// Call the keydown or keyup handler of each app, bound to the given context,
// until an app consumes the event. Returns whether the event was consumed
bool Window::forward_key_to_apps (
	const std::vector<::Wenv::Apps::App *> &apps,
	::Wenv::Context *ctx,
	WPARAM wParam,
	int mods,
	bool pressed)
{
	for (auto app : apps)
	{
		app->with_context (ctx);

		bool consumed = pressed ? app->handle_keydown (wParam, mods)
		                         : app->handle_keyup (wParam, mods);

		if (consumed)
		{
			return true;
		}
	}

	return false;
}

void Window::handle_mousemove (WPARAM wParam, LPARAM lParam)
{
	mouse_x = LOWORD (lParam);
	mouse_y = HIWORD (lParam);

	// The moves with a mouse button held down are the drags: they are
	// forwarded to the focused app of the current display, the app that
	// could have started the drag with the button press
	if ((wParam & (MK_LBUTTON | MK_RBUTTON)) && current_display != nullptr && char_width > 0 && char_height > 0)
	{
		// Modifier state: 1 = Ctrl, 2 = Shift, 4 = Alt, 256 = the right
		// button is the one held down (the same encoding the clicks use)
		int mods = 0;

		if (wParam & MK_CONTROL)
		{
			mods |= 1;
		}
		if (wParam & MK_SHIFT)
		{
			mods |= 2;
		}
		if (key_state[VK_MENU])
		{
			mods |= 4;
		}
		if (wParam & MK_RBUTTON)
		{
			mods |= ::Wenv::Apps::MOUSE_RIGHT_BUTTON;
		}

		if (current_display->handle_mouse_move (mouse_x / char_width, mouse_y / char_height, mods))
		{
			invalidate_modified ();
			return;
		}
	}

	invalidate_modified ();
}

void Window::handle_mouse_click (WPARAM wParam, LPARAM lParam, bool right_button, bool double_click)
{
	if (current_display == nullptr || char_width <= 0 || char_height <= 0)
	{
		return;
	}

	// Keep the pressed-state table of the clicked button in sync with the
	// up event that ends it
	key_state[right_button ? VK_RBUTTON : VK_LBUTTON] = true;

	// The click position in pixels converted to character cells
	auto x = LOWORD (lParam) / char_width;
	auto y = HIWORD (lParam) / char_height;

	// Modifier state: 1 = Ctrl, 2 = Shift, 4 = Alt (the mouse messages report
	// only the first two; alt is read from the pressed-key table), plus the
	// bits telling the button the click came from and its count
	int mods = 0;

	if (wParam & MK_CONTROL)
	{
		mods |= 1;
	}
	if (wParam & MK_SHIFT)
	{
		mods |= 2;
	}
	if (key_state[VK_MENU])
	{
		mods |= 4;
	}
	if (right_button)
	{
		mods |= ::Wenv::Apps::MOUSE_RIGHT_BUTTON;
	}
	if (double_click)
	{
		mods |= ::Wenv::Apps::MOUSE_DOUBLE_CLICK;
	}

	if (current_display->handle_mouse_click (x, y, mods))
	{
		invalidate_modified ();
	}
}

// A mouse wheel notch: the message reports the wheel position in screen
// coordinates, so they are converted into the client ones before the
// division into character cells; the event is then passed to the app under
// the mouse
void Window::handle_mouse_wheel (WPARAM wParam, LPARAM lParam)
{
	if (current_display == nullptr || char_width <= 0 || char_height <= 0)
	{
		return;
	}

	// The signed wheel delta: one notch is WHEEL_DELTA and rolls one step,
	// up (the negative direction) or down (the positive one)
	auto delta = (short) HIWORD (wParam);

	if (delta == 0)
	{
		return;
	}

	POINT point { (short) LOWORD (lParam), (short) HIWORD (lParam) };
	ScreenToClient (hwnd, &point);

	if (current_display->handle_mouse_wheel (point.x / char_width, point.y / char_height, delta > 0 ? -1 : 1, current_mods ()))
	{
		invalidate_modified ();
	}
}

bool Window::get_key_state (int key) const
{
	if (key < 0 || key >= 256)
	{
		return false;
	}

	return key_state[key];
}

}
