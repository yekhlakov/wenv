#pragma once

#include <string>
#include "../App.h"

namespace Wenv::Apps
{

// Toggle the quicksearch popup of the given file list panel (Ctrl+F or Alt+S):
// the first call shows it over the top of the panel (an empty input and the
// case-insensitive checkbox checked), a repeated call closes it
void toggle_quick_search (::Wenv::Display::Display *display, ::Wenv::Context *panel);

// The quicksearch popup content: the single-line client area holds the
// "Search: " label, the text input box, the "A=a" case checkbox and the
// number of the found entries. The typed text is kept in the "modal" context
// (along with the cursor, the checkbox state and the result count) and is
// applied as a regular expression to the file list of the panel the popup was
// opened for as it changes
class QuickSearch : public App
{
	// The client area the popup was last drawn in
	::Wenv::Display::Rect own_area;

	// The per-parameter accessors to the current context (see the .cpp)
	std::wstring * get_input ();
	int * get_cursor ();
	bool * get_case_insensitive ();

	// Apply the current input to the file list panel the popup belongs to
	bool run_search ();

	// Redraw the popup (with its border) on top of the display
	void refresh_popup ();

public:
	QuickSearch (const std::wstring &n) : App { n } {}

	virtual void draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area) override;
	virtual void redraw (const std::string &path) override;
	virtual bool handle_keydown (unsigned int key, int modifiers) override;
	virtual bool handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers) override;
};

} // namespace Wenv::Apps
