#include <format>
#include "Display.h"
#include "Modal.h"
#include "Window.h"
#include "../apps/App.h"
#include "../Context.h"
#include "../layout/Grid.h"

namespace Wenv::Display
{

// The current pressed state of the given key (proxied to the window)
bool Display::get_key_state (int key) const
{
	if (window == nullptr)
	{
		return false;
	}

	return window->get_key_state (key);
}

// Find the app the given point falls into within the given grid, recursing into
// nested grids. The point is in display (character) coordinates. Empty when the
// point hits no app: a border, an empty block or the space between blocks
Display::App_hit Display::find_app_at (::Wenv::Layout::Grid &grid, const std::string &path, int x, int y, ::Wenv::Context *ctx)
{
	// The default context for the blocks of the grid
	if (ctx == nullptr)
	{
		ctx = grid.context;
	}

	int bnum = 0;
	for (auto &b : grid.blocks)
	{
		auto bpath = std::format ("{}.{}", path, bnum++);

		auto instance = b.instances.find (bpath);
		if (instance == b.instances.end ())
		{
			// The grid has not been baked yet: its geometry is unknown
			continue;
		}

		auto &container = instance->second.container_dimensions;

		// Skip the blocks the point does not fall into at all
		if (x < container.x || x >= container.x + container.width ||
			y < container.y || y >= container.y + container.height)
		{
			continue;
		}

		// A block app is drawn on top of a nested grid, so it takes precedence
		if (b.app != nullptr)
		{
			auto area = b.get_client_dimensions (bpath);

			if (x >= area.x && x < area.x + area.width &&
				y >= area.y && y < area.y + area.height)
			{
				return { b.app, b.get_context (ctx), bpath, area };
			}
		}

		// Look for a deeper app inside the nested grid; an app must be a hit
		// even when its client area overlaps that of the parent block
		if (b.grid != nullptr)
		{
			auto hit = find_app_at (*b.grid, bpath, x, y, b.get_context (ctx));

			if (hit)
			{
				return hit;
			}
		}
	}

	return {};
}

// The app (and its client area) under the given character coordinates. While
// a modal is visible only the apps of the modal are examined, otherwise the
// apps of the current layout; a point on a border hits no app
Display::App_hit Display::find_hit_app (int x, int y)
{
	if (current_modal != nullptr)
	{
		if (current_modal->grid == nullptr)
		{
			return {};
		}

		return find_app_at (*current_modal->grid, "modal", x, y, get_context ("modal"));
	}

	if (grid == nullptr)
	{
		return {};
	}

	return find_app_at (*grid, "root", x, y);
}

// Handle a mouse click at the given character coordinates. The click goes to
// the app under the mouse (a modal one when a modal is visible). A popup
// ignores the clicks inside it except those its app handles; a click outside
// the popup closes it and reaches the apps underneath. Returns true when an app
// handled the click or the popup was closed (the caller invalidates the
// modified characters)
bool Display::handle_mouse_click (int x, int y, int modifiers)
{
	auto popup_closed = false;

	if (current_modal != nullptr && current_modal->is_popup)
	{
		auto rect = current_modal->popup_rect;
		auto inside = x >= rect.x && x < rect.x + rect.width &&
			y >= rect.y && y < rect.y + rect.height;

		if (inside)
		{
			auto hit = find_hit_app (x, y);

			if (!hit)
			{
				// A click on the popup border is ignored
				return false;
			}

			Pos position { x - hit.client_area.x, y - hit.client_area.y };
			return hit.app->with_context (hit.context)->handle_click (hit.client_area, position, modifiers);
		}

		// A click outside the popup closes it and invokes the normal action
		close_modal ();
		popup_closed = true;
	}

	auto hit = find_hit_app (x, y);

	if (!hit)
	{
		return popup_closed;
	}

	// The position of the click within the app's client area
	Pos position { x - hit.client_area.x, y - hit.client_area.y };

	auto handled = hit.app->with_context (hit.context)->handle_click (hit.client_area, position, modifiers);

	// The click handler may have changed app state (selection, sort mode,
	// focus); the caller invalidates the modified characters when the click
	// was handled
	return handled || popup_closed;
}

// Handle a mouse move with a mouse button held down (a drag): the event goes
// to the focused app of the current layout, the app that could have started
// the drag with the button press; the app ignores the moves unless a drag
// of its own is in progress; the modifiers tell which button is held down.
// While a modal is visible the drags do not reach the apps underneath.
// Returns true when an app handled the drag (the caller invalidates the
// modified characters)
bool Display::handle_mouse_move (int x, int y, int modifiers)
{
	if (current_modal != nullptr || focused_context == nullptr)
	{
		return false;
	}

	auto focused_app = focused_context->get<::Wenv::Apps::App> ("focused-app");
	auto path = focused_context->get<std::string> ("focused-path");

	if (focused_app == nullptr || path == nullptr)
	{
		return false;
	}

	// The position of the mouse within the focused app's client area; it
	// may lie outside of it when the drag has left the area
	auto area = focused_app->get_client_area (*path);
	Pos position { x - area.x, y - area.y };

	return focused_app->with_context (focused_context)->handle_mouse_drag (area, position, modifiers);
}

// Handle a mouse wheel roll at the given character coordinates: like a
// click, the event goes to the app under the mouse (a modal one when a
// modal is visible). Returns true when an app handled the wheel (the caller
// invalidates the modified characters)
bool Display::handle_mouse_wheel (int x, int y, int direction, int modifiers)
{
	auto hit = find_hit_app (x, y);

	if (!hit)
	{
		return false;
	}

	// The position of the wheel within the app's client area
	Pos position { x - hit.client_area.x, y - hit.client_area.y };

	return hit.app->with_context (hit.context)->handle_mouse_wheel (hit.client_area, position, direction, modifiers);
}

} // namespace Wenv::Display