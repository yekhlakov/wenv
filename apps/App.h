#pragma once
#include <string>
#include <unordered_map>
#include "../Types.h"

namespace Wenv::Apps
{

// The mouse events carry the keyboard modifiers in their modifiers argument
// (1 = Ctrl, 2 = Shift, 4 = Alt) along with the bits below telling which
// button the event came from and whether it is a double click
inline constexpr int MOUSE_RIGHT_BUTTON = 256;
inline constexpr int MOUSE_DOUBLE_CLICK = 512;

// The application
class App
{
protected:

	std::wstring name;

	::Wenv::Display::Display *current_display = nullptr;
	std::unordered_map<std::string, ::Wenv::Display::Rect> client_areas;

public:
	App (const std::wstring &n) : name { n } {}

	::Wenv::Context *current_context = nullptr;

	// The app may require the core to forward all keypresses to it regardles of current focus
	// (The modal boxes do not allow keypresses propagate to such apps)
	virtual bool wants_all_keypresses () { return false; }

	// Set current context for the application
	virtual App *with_context (::Wenv::Context *c) { current_context = c; return this; }

	// The core calls this function when it requires the app to redraw its contents
	virtual void draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area)
	{
		current_display = &display;
		client_areas[path] = client_area;
	}

	// The function to redraw the app (when it itself decides to do so)
	virtual void redraw (const std::string &path) {}

	// The core calls this function when the app gets focus (from another app)
	virtual void focus () {}

	// The core calls this function when the app loses focus (to another app)
	virtual void blur () {}

	// The core calls this function when the app gets clicked. The position is
	// relative to the client area top-left; the modifiers tell the keyboard
	// modifiers held (1 = Ctrl, 2 = Shift, 4 = Alt) along with the button
	// (MOUSE_RIGHT_BUTTON) and the click count (MOUSE_DOUBLE_CLICK). The
	// function must return true when the click changed the app state and a
	// redraw of the app is needed
	virtual bool handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers) { return false; }

	// The core calls this function while the user moves the mouse with a
	// mouse button held down (a drag). The event goes to the focused app of
	// the display; the position is relative to the client area top-left and
	// may lie outside of it when the drag has left the area; the modifiers
	// tell which button is held down. Returns true when the drag changed the
	// app state and a redraw is needed
	virtual bool handle_mouse_drag (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers) { return false; }

	// The core calls this function when the user rolls the mouse wheel over
	// the app: the event goes to the app under the mouse (a modal one when a
	// modal is visible). The direction is -1 for a notch up and 1 for a notch
	// down; the position is relative to the client area top-left. Returns
	// true when the wheel changed the app state and a redraw is needed
	virtual bool handle_mouse_wheel (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int direction, int modifiers) { return false; }

	// The core calls this function when the user presses a key AND the app is in
	// focus. Returns false when the event was a no-op; true when it changed the
	// app state and a redraw of the app is needed
	virtual bool handle_keydown (unsigned int key, int modifiers) { return false; }

	// The core calls this function when the user releases a key AND the app is in
	// focus. Returns false when the event was a no-op; true when it changed the
	// app state and a redraw of the app is needed
	virtual bool handle_keyup (unsigned int key, int modifiers) { return false; }

	virtual ::Wenv::Display::Rect get_client_area (const std::string &path);
};


}
