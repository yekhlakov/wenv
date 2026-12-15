#pragma once

#include <atomic>
#include <string>
#include <unordered_map>
#include <vector>
#include "Character.h"
#include "Modal.h"
#include "Palette.h"
#include "..\Types.h"

namespace Wenv::Display {

struct Window;
struct Modal;

struct Display
{
	inline static const int PF_LEFT = 0;
	inline static const int PF_CENTER = 1;
	inline static const int PF_RIGHT = 2;
	inline static const int PF_TOP = 0;
	inline static const int PF_VCENTER = 4;
	inline static const int PF_BOTTOM = 8;
	inline static const int PF_CLIP = 0;
	inline static const int PF_NOCLIP = 16;
	inline static const int PF_ERASE_BACKGROUND = 32;

    std::vector<std::vector<Character>> data;

	std::wstring name;

	Palette *current_palette = nullptr;
    int current_palette_color = 0;
    int current_foreground_color = 0;
    int current_background_color = 0;

	::Wenv::Layout::Grid * grid = nullptr;
	std::vector<::Wenv::Apps::App *> all_apps;
	std::vector<::Wenv::Apps::App *> listening_apps;
	std::unordered_map<std::string, ::Wenv::Context *> contexts;

	// The modal currently drawn on top of the display contents (nullptr = no modal)
	::Wenv::Display::Modal *current_modal = nullptr;

	// Named modals available to the display
	std::unordered_map<std::string, ::Wenv::Display::Modal *> modals;

	::Wenv::Apps::App *focused_app = nullptr;
	::Wenv::Context *focused_context = nullptr;

	// The text cursor: its position in characters, its visibility and whether
	// it is drawn as the whole cell in its highlight color variant (overwrite
	// mode) or as a bar at the bottom of the cell (insert mode)
	bool is_cursor_visible = true;
	bool is_cursor_overwrite = false;
	Pos cursor_position { 10, 10 };

	// The current blink phase of the text cursor; toggled twice a second by
	// the window blinker thread, so it must be atomic
	std::atomic<bool> cursor_blink { true };

	::Wenv::Apps::App *add_app (::Wenv::Apps::App *a);
	::Wenv::Context * add_context (::Wenv::Context *c);
	::Wenv::Context *get_context (const std::string &n);
	::Wenv::Display::Modal *add_modal (const std::string &n, ::Wenv::Display::Modal *m);
	::Wenv::Display::Modal *get_modal (const std::string &n);

	// Put the given title, text, buttons and the prefilled text input into
	// the "modal" context, mark the named modal as the current one and redraw
	// the display. A negative active_button means no active button of the
	// bottom row: the keyboard focus starts in another row of the modal
	void show_modal (
		const std::string &modal_name,
		const std::wstring &title,
		const std::wstring &text,
		const std::vector<::Wenv::Display::ModalButton> &buttons,
		const std::string &border_color = ::Wenv::Display::Palette::Active_element_color,
		const std::string &title_color = ::Wenv::Display::Palette::Default_color,
		const std::string &text_color = ::Wenv::Display::Palette::Default_color,
		const std::wstring &input = L"",
		int active_button = 0
	);

	// Close the currently shown modal (if any) and redraw the display without
	// it: the apps of the closed modal no longer hold the text cursor, so it
	// is hidden as well (the apps that own it make it visible again during
	// their redraw). Unlike the button commands, no button is activated
	void close_modal ();

	// Get the global context shared across all displays (owned by the window)
	::Wenv::Context *get_persistent_context ();

	Window *window = nullptr;

	// The current pressed state of the given key (proxied to the window)
	bool get_key_state (int key) const;

	// A hit test result: the app under a point, the context it must be shown
	// with and the client area of the block that holds it
	struct App_hit
	{
		::Wenv::Apps::App *app = nullptr;
		::Wenv::Context *context = nullptr;
		std::string path;
		Rect client_area { 0, 0, 0, 0 };

		explicit operator bool () const { return app != nullptr; }
	};

	// Handle a mouse click at the given character coordinates. A click outside
	// a popup closes it and reaches the app underneath. Returns true when an
	// app handled the click or a popup was closed (the caller invalidates the
	// modified characters)
	bool handle_mouse_click (int x, int y, int modifiers);

	// Handle a mouse move with a mouse button down (a drag): the event goes
	// to the focused app, which ignores it unless a drag of its own is in
	// progress; the modifiers tell which button is held down. Returns true
	// when an app handled the drag
	bool handle_mouse_move (int x, int y, int modifiers);

	// Handle a mouse wheel roll at the given character coordinates. Like a
	// click, the event goes to the app under the mouse; the direction is -1
	// for a notch up and 1 for a notch down. Returns true when an app
	// handled the wheel (the caller invalidates the modified characters)
	bool handle_mouse_wheel (int x, int y, int direction, int modifiers);

	// The app (and its client area) under the given character coordinates:
	// a modal app when a modal is visible, an app of the current layout
	// otherwise. Empty when the point hits no app (a border or the space
	// between blocks)
	App_hit find_hit_app (int x, int y);

	// Find the app (and its client area) the given point falls into within the
	// given grid, recursing into nested grids. Empty when the point hits no app
	// (a border or the space between blocks)
	App_hit find_app_at (::Wenv::Layout::Grid &grid, const std::string &path, int x, int y, ::Wenv::Context *ctx = nullptr);

	Display (const std::wstring &n);
	~Display ();

    // Resize the display
    void resize (size_t width, size_t height);


	Display *with_palette (Palette *p);

	// Set the drawing colors from the named palette entry; the variant is
	// one of the Palette::Variant_... constants (true and false are accepted
	// for the highlighted and the regular one respectively)
	Display *with_color (const std::string &n, int variant = Palette::Variant_regular);

	// OUTPUT

	// Set the palette color (or real color) for subsequent output operations
 	void set_color (int pc = 0, int fg = 0, int bg = 0);

	// Print character to specified position
	void print_char (size_t pos, size_t ln, wchar_t ch);

	// Print line left to right starting from specified position
	void print_line (size_t pos, size_t ln, const std::wstring & s);

	// Extended printing
	void print_line (Rect container, const std::wstring &s, int flags = 0);

	// Compute the dimensions of the minimal rectangle (in characters) this text can be
	// printed into, with word wrapping. The result may exceed the max limits if the text
	// forces it; the limits only add a penalty to the area when options are compared.
	// If out_lines is not null, it is populated with the lines of the wrapped text.
	Rect get_min_rectangle (const std::wstring &text, int min_width = 1, int min_height = 1, int max_width = 666, int max_height = 666, std::vector<std::wstring> *out_lines = nullptr);

	// Print line top to bottom starting from specified position
	void print_line_v (size_t pos, size_t ln, const std::wstring & s);

	// Draw a grid (recursively). All its boundaries are drawn in the given palette
	// color (highlight variant if requested), ignoring the ambient drawing colors
	void draw_grid (::Wenv::Layout::Grid &grid, std::string path, ::Wenv::Context *ctx = nullptr, const std::string &color = ::Wenv::Display::Palette::Default_color, bool highlight = false);

	// Draw a grid block (using its boundary strings) in the given palette color
	void draw_block_boundary (::Wenv::Layout::Block &b, const std::string &path, const std::string &color = ::Wenv::Display::Palette::Default_color, bool highlight = false);

	// Redraw grid boundaries that cross the given display row within the given
	// horizontal span (recursively). App contents are not redrawn; use this to
	// restore borders that a title was drawn over. The boundaries are drawn in the
	// given palette color, ignoring the ambient drawing colors
	void redraw_boundaries_on_row (int y, int x_begin, int x_end, const std::string &color = ::Wenv::Display::Palette::Default_color);
	void redraw_boundaries_on_row (::Wenv::Layout::Grid &grid, std::string path, int y, int x_begin, int x_end, const std::string &color = ::Wenv::Display::Palette::Default_color);

	// Draw rectangular box with constant border
	void draw_box (size_t pos, size_t ln, size_t w, size_t h, int btype);
};

} // namespace Wenv::Display
